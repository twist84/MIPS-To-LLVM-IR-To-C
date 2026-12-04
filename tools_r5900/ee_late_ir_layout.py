#!/usr/bin/env python3
"""Conservative available GPR values and diagnostic quiet-mode branch layout."""
import re

TOKEN = re.compile(r'%[A-Za-z_][A-Za-z0-9_.]*')
GEP = re.compile(r'^  (%[\w.]+) = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 0, i32 ([0-9]+), i32 ([01])$')
LOAD = re.compile(r'^  (%[\w.]+) = load i64, ptr (%[\w.]+)$')
STORE = re.compile(r'^  store i64 (%[\w.]+|-?[0-9]+), ptr (%[\w.]+)$')
HEADER = re.compile(r'(?m)^define i32 @ee_fn_([0-9a-f]{8})\(ptr %cpu, ptr %rt\) \{\n')
LABEL = re.compile(r'(?m)^([A-Za-z_][\w.]*):\n')
EDGE = re.compile(r'\blabel %([A-Za-z_][\w.]*)')
BARRIER = re.compile(r'^  (?:%[\w.]+ = )?(?:(?:tail|musttail|notail) )?(?:call|store|fence|atomicrmw|cmpxchg|va_arg|load (?:atomic|volatile))\b')
UNSUPPORTED = re.compile(r'\b(?:invoke|callbr|indirectbr|resume|catchswitch|catchret|cleanupret)\b')
BRANCH = re.compile(r'(?m)^  br i1 (%[\w.]+), label %([\w.]+), label %([\w.]+)$')
FASTMEM = re.compile(r'fastmem_(word|scalar|quad|other_scalar)_direct_(\d+)')


def body_bounds(source, owner):
    headers = list(HEADER.finditer(source))
    if len(headers) != 1 or int(headers[0][1], 16) != owner:
        raise ValueError("unexpected guest entry signature")
    start = headers[0].end()
    end = source.find("\n}", start)
    if end < 0:
        raise ValueError("missing guest body end")
    return start, end


def forward(source, owner, *, cross_block=True, merge_phi=True):
    """Forward known exact-lane values. Keep every architectural store.

    Calls and unrecognised writes are barriers; no alias contract is added.
    Backedges and independently dispatched entries are not assumed to carry
    a known value. No speculation, callback bypass or deferred writeback.
    """
    source = source.replace("\r\n", "\n")
    start, end = body_bounds(source, owner)
    body = source[start:end] + "\n"
    labels = list(LABEL.finditer(body))
    if not labels or labels[0][0] != "entry:\n" or labels[0].start() != 0:
        raise ValueError("unexpected guest block layout")
    blocks = {m[1]: body[m.end():labels[i+1].start() if i+1 < len(labels)
                            else len(body)].splitlines()
              for i, m in enumerate(labels)}
    if len(blocks) != len(labels) or "%p34_phi_" in source:
        raise ValueError("duplicate block labels or generated name collision")
    addresses = {}
    predecessors = {name: [] for name in blocks}
    for name, lines in blocks.items():
        for line in lines:
            if line.lstrip().startswith(";"):
                continue
            if UNSUPPORTED.search(line):
                raise ValueError("unsupported control-flow instruction")
            m = GEP.fullmatch(line)
            if m:
                if m[1] in addresses or not 0 <= int(m[2]) < 32:
                    raise ValueError("invalid GPR address")
                addresses[m[1]] = (int(m[2]), int(m[3]))
            for target in EDGE.findall(line):
                if target not in blocks:
                    raise ValueError("unknown successor")
                predecessors[target].append(name)
    facts_out = {}
    replacements = {}
    removed = set()
    inserted = {}
    counts = {"loads": 0, "local_forwarded": 0, "cross_block_forwarded": 0, "phis": 0}
    for name, lines in blocks.items():
        preds = predecessors[name]
        facts = {}
        if cross_block and name != "entry" and preds and all(p in facts_out for p in preds):
            first, *rest = sorted(preds)
            facts = {lane: value for lane, value in facts_out[first].items()
                     if all(facts_out[p].get(lane) == value for p in rest)}
            if merge_phi and len(preds) > 1:
                common = set.intersection(*(set(facts_out[p]) for p in preds))
                for lane in sorted(common - set(facts)):
                    values = [facts_out[p][lane][0] for p in preds]
                    if len(set(values)) == 1:
                        facts[lane] = (values[0], facts_out[first][lane][1])
                    else:
                        reg, half = lane
                        value = f"%p34_phi_{len(facts_out)}_{reg}_{half}"
                        incoming = ", ".join(f"[ {v}, %{p} ]" for v, p in zip(values, preds))
                        inserted.setdefault(name, []).append(f"  {value} = phi i64 {incoming}")
                        facts[lane] = (value, name)
                        counts["phis"] += 1
        for i, line in enumerate(lines):
            load = LOAD.fullmatch(line)
            store = STORE.fullmatch(line)
            if load and load[2] in addresses:
                counts["loads"] += 1
                lane = addresses[load[2]]
                if lane in facts:
                    value, origin = facts[lane]
                    replacements[load[1]] = value
                    removed.add((name, i))
                    counts["local_forwarded" if origin == name else "cross_block_forwarded"] += 1
                else:
                    facts[lane] = (load[1], name)
            elif store and store[2] in addresses:
                value = replacements.get(store[1], store[1])
                facts[addresses[store[2]]] = (value, name)
            elif BARRIER.match(line):
                facts.clear()
        facts_out[name] = facts
    result = []
    for name, lines in blocks.items():
        result.append(name + ":")
        result.extend(inserted.get(name, ()))
        for i, line in enumerate(lines):
            if (name, i) not in removed:
                result.append(TOKEN.sub(lambda m: replacements.get(m[0], m[0]), line))
    return source[:start] + "\n".join(result) + source[end:], counts


def layout(source, owner, *, slow_memory=False):
    """Add heuristic weights only to recognised runtime control branches.

    These are not measured PGO counts. Both successors and every operation
    remain present, including fastmem, observers, exception and yield paths.
    No guest control-flow branch is annotated.
    """
    source = source.replace("\r\n", "\n")
    start, end = body_bounds(source, owner)
    existing = [int(x) for x in re.findall(r"!(\d+)\b", source)]
    first = max(existing, default=-1) + 1
    weights = {True: first, False: first + 1}
    counts = {"quiet": 0, "slow_memory": 0}

    def annotate(match):
        yes, no = match[2], match[3]
        hot = None
        for a, b in (("store_trace_invoke_", "store_trace_done_"),
                     ("alu_count_observed_", "alu_count_fast_"),
                     ("memory_alignment_fault_", "memory_alignment_ok_"),
                     ("event_budget_yield_", "event_budget_continue_")):
            if yes.startswith(a) and no == b + yes[len(a):]:
                hot = False
            elif no.startswith(a) and yes == b + no[len(a):]:
                hot = True
            if hot is not None:
                counts["quiet"] += 1
                break
        if hot is None and slow_memory:
            for direct, slow, direction in ((yes, no, False), (no, yes, True)):
                m = FASTMEM.fullmatch(direct)
                if m and slow == f"fastmem_{m[1]}_slow_{m[2]}":
                    hot = direction
                    counts["slow_memory"] += 1
                    break
        if hot is None:
            return match[0]
        return f"{match[0]}, !prof !{weights[hot]}"

    body = BRANCH.sub(annotate, source[start:end])
    if not any(counts.values()):
        return source, counts
    result = source[:start] + body + source[end:]
    result += (f'\n!{first} = !{{!"branch_weights", i32 127, i32 1}}\n'
               f'!{first + 1} = !{{!"branch_weights", i32 1, i32 127}}\n')
    return result, counts


def identical_coff(a, b):
    """Exact standard x64 COFF equality except TimeDateStamp bytes 4..7."""
    return (len(a) == len(b) and len(a) >= 20 and
            a[:2] == b[:2] == b"\x64\x86" and
            a[:4] == b[:4] and a[8:] == b[8:])
