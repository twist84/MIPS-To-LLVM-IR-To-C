"""P5u site-local ordered product reuse and conservative CFG audit."""
import re
from vu1_reuse_probe import accessor, counter

SITE_COUNTERS = ("product_calls", "previous_call_hits", "previous_four_calls_hits")


def analyse_sites(ir, index):
    match = re.search(r"(?m)^define dso_local (?:hidden )?i32 @ee_vu1_program_" +
                      str(index) + r"\([^\n]*\) \{\n", ir)
    if not match:
        raise ValueError("missing native program body")
    end = ir.find("\n}\n", match.end())
    if end < 0:
        raise ValueError("missing native program end")
    body = ir[match.end():end]
    labels = list(re.finditer(r"(?m)^([-a-zA-Z$._0-9]+):[ \t]*$", body))
    blocks = {m[1]: body[m.end():labels[i + 1].start() if i + 1 < len(labels) else len(body)]
              for i, m in enumerate(labels)}
    if "entry" not in blocks:
        raise ValueError("missing entry block")
    edges = {name: set(re.findall(r"\blabel %([-a-zA-Z$._0-9]+)", block))
             for name, block in blocks.items()}
    if any(not succ <= blocks.keys() for succ in edges.values()):
        raise ValueError("unresolved CFG edge")
    reachable, pending = set(), ["entry"]
    while pending:
        node = pending.pop()
        if node not in reachable:
            reachable.add(node)
            pending.extend(edges[node] - reachable)
    pred = {node: set() for node in reachable}
    for node in reachable:
        for dst in edges[node]:
            pred[dst].add(node)
    bits = {node: 1 << i for i, node in enumerate(sorted(reachable))}
    all_bits = (1 << len(bits)) - 1
    dom = {node: all_bits for node in reachable}
    dom["entry"] = bits["entry"]
    changed = True
    while changed:
        changed = False
        for node in sorted(reachable - {"entry"}):
            v = all_bits
            for p in pred[node]:
                v &= dom[p]
            v |= bits[node]
            if dom[node] != v:
                dom[node], changed = v, True
    loops = []
    for src in sorted(reachable):
        for dst in sorted(edges[src]):
            if dom[src] & bits[dst]:
                members, work = {dst, src}, [src] if src != dst else []
                while work:
                    node = work.pop()
                    for p in pred[node] - members:
                        members.add(p)
                        work.append(p)
                loops.append({"header": dst, "latch": src, "blocks": sorted(members)})
    sites, ordinals = [], {}
    for block, content in blocks.items():
        pc_match = re.fullmatch(r"(?:pair|body|next|retire|alternate)_(\d+)", block)
        for line in content.splitlines(keepends=True):
            for helper, ty, width in (("vu_fmac4", "<4 x i32>", 128), ("vu_fmac", "i32", 32)):
                pattern = (r"@" + helper + r"\(i32 (\d+), " + re.escape(ty) +
                           r" (.*?), " + re.escape(ty) + r" (.*?), " +
                           re.escape(ty) + r" (.*?), ")
                call = re.search(pattern, line)
                if not call or int(call[1]) not in (2, 3, 4):
                    continue
                if not pc_match:
                    raise ValueError("product call has no authenticated PC label")
                pc = int(pc_match[1])
                if not 0 <= pc < 0x4000 or pc & 7:
                    raise ValueError("invalid product PC")
                ordinal = ordinals.get(pc, 0)
                ordinals[pc] = ordinal + 1
                sites.append({"pc": pc, "ordinal": ordinal, "block": block, "helper": helper,
                              "kind": int(call[1]), "width": width, "type": ty,
                              "lhs": call[3], "rhs": call[4], "line": line,
                              "loop_headers": sorted({loop["header"] for loop in loops
                                                      if block in loop["blocks"]}),
                              "hoist": "refused: operands, flags, delay slots and loop invariance not proven"})
    return {"sites": sites, "natural_loops": loops, "reachable_blocks": len(reachable)}


def instrument_site(ir, index, selector=None):
    audit = analyse_sites(ir, index)
    sites = audit["sites"]
    if selector is not None:
        sites = [s for s in sites if (s["pc"], s["ordinal"]) == selector]
    if not sites:
        raise ValueError("no matching PC-attributed product site")
    site = min(sites, key=lambda s: (not bool(s["loop_headers"]), s["pc"], s["ordinal"]))
    ty, width = site["type"], site["width"]
    key_ty = f"i{width * 2}"
    if ir.count(site["line"]) != 1:
        raise ValueError("ambiguous exact product call")
    ir = ir.replace(site["line"], f"  call void @p5u_site_observe({ty} {site['lhs']}, "
                    f"{ty} {site['rhs']})\n" + site["line"], 1)
    lines = ["@p5s_counts = internal global [3 x i64] zeroinitializer, align 8",
             f"@p5u_site_keys = internal global [4 x {key_ty}] zeroinitializer, align 16",
             "@p5u_site_valid = internal global i32 0, align 4",
             f"define internal void @p5u_site_observe({ty} %a, {ty} %b) noinline nounwind {{",
             "entry:"]
    if width == 128:
        lines += ["  %abits = bitcast <4 x i32> %a to i128",
                  "  %bbits = bitcast <4 x i32> %b to i128"]
    else:
        lines += ["  %abits = add i32 %a, 0", "  %bbits = add i32 %b, 0"]
    lines += [f"  %alo = zext i{width} %abits to {key_ty}",
              f"  %bhi = zext i{width} %bbits to {key_ty}",
              f"  %shift = shl {key_ty} %bhi, {width}",
              f"  %key = or {key_ty} %alo, %shift",
              "  %valid = load i32, ptr @p5u_site_valid, align 4"]
    for i in range(4):
        lines += [f"  %kp{i} = getelementptr [4 x {key_ty}], ptr @p5u_site_keys, i32 0, i32 {i}",
                  f"  %old{i} = load {key_ty}, ptr %kp{i}, align 1",
                  f"  %eq{i} = icmp eq {key_ty} %old{i}, %key",
                  f"  %v{i} = icmp ugt i32 %valid, {i}",
                  f"  %hit{i} = and i1 %eq{i}, %v{i}"]
    lines += ["  %h01 = or i1 %hit0, %hit1", "  %h23 = or i1 %hit2, %hit3",
              "  %any = or i1 %h01, %h23", "  %prev64 = zext i1 %hit0 to i64",
              "  %any64 = zext i1 %any to i64",
              counter(0, "site_calls").rstrip(), counter(1, "site_prev", "%prev64").rstrip(),
              counter(2, "site_any", "%any64").rstrip()]
    for i in range(3, 0, -1):
        lines.append(f"  store {key_ty} %old{i-1}, ptr %kp{i}, align 1")
    lines += [f"  store {key_ty} %key, ptr %kp0, align 1",
              "  %full = icmp uge i32 %valid, 4", "  %inc = add i32 %valid, 1",
              "  %nextvalid = select i1 %full, i32 4, i32 %inc",
              "  store i32 %nextvalid, ptr @p5u_site_valid, align 4", "  ret void", "}"]
    return "\n".join(lines) + "\n" + ir + "\n" + accessor(index), {
        "selected_site": site, "audit": audit, "hoists_applied": 0}
