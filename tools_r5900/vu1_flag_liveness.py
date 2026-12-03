"""Conservative dead history writes for the exact lifted eight-entry VU flag rings."""
import hashlib
import re
from collections import deque

HELPERS_SHA = "fb071fcdd1219df76a7d607139c5489777e7d6f09fe6ac7fe92480db1bfeb353"
RINGS = ("mac", "clip")
DEPTH = 8


def require(ok, message):
    if not ok:
        raise ValueError(message)


def dead_writes(blocks, edges, events):
    """Minimum number of subsequent writes on any path to a read, capped at 8."""
    predecessors = {b: [] for b in blocks}
    for b, successors in edges.items():
        for successor in successors:
            predecessors[successor].append(b)
    distances = dict.fromkeys(blocks, DEPTH)
    queue = deque(blocks)
    pending = set(blocks)
    while queue:
        b = queue.popleft()
        pending.remove(b)
        d = min((distances[s] for s in edges[b]), default=DEPTH)
        for _, op in reversed(events[b]):
            d = 0 if op == "read" else min(DEPTH, d + 1)
        if d < distances[b]:
            distances[b] = d
            for predecessor in predecessors[b]:
                if predecessor not in pending:
                    pending.add(predecessor)
                    queue.append(predecessor)
    dead = set()
    for b in blocks:
        d = min((distances[s] for s in edges[b]), default=DEPTH)
        for index, op in reversed(events[b]):
            if op == "read":
                d = 0
            else:
                if d == DEPTH:
                    dead.add(index)
                d = min(DEPTH, d + 1)
    return dead


def transform(source, rings=RINGS):
    source = source.replace("\r\n", "\n")
    require(set(rings) <= set(RINGS), "unknown flag ring")
    helpers = re.search(r"define internal void @vu_flag_push\(.*?\n}\n\ndefine internal i32 @vu_flag_read\(.*?\n}", source, re.S)
    require(helpers and hashlib.sha256(helpers.group().encode()).hexdigest() == HELPERS_SHA,
            "flag history helper semantics changed")
    entry = re.search(r"(?m)^define dso_local (?:hidden |dllexport )?i32 @ee_vu1_program(?:_\d+)?\([^\n]*\) \{\n", source)
    require(entry, "unrecognised VU1 entry")
    end = source.index("\n}", entry.end())
    lines = source[entry.end():end].splitlines()
    blocks = {}
    current = None
    for i, line in enumerate(lines):
        if (label := re.fullmatch(r"([\w.]+):", line)):
            current = label.group(1)
            require(current not in blocks, "duplicate CFG block")
            blocks[current] = []
        else:
            require(current is not None, "missing entry label")
            blocks[current].append(i)
    edges = {}
    for b, indices in blocks.items():
        instructions = [lines[i].strip() for i in indices if lines[i].strip() and not lines[i].lstrip().startswith(";")]
        require(instructions, "empty block")
        terminators = [i for i, line in enumerate(instructions) if re.match(
            r"(br|switch|ret|unreachable|invoke|indirectbr|callbr|resume|catchswitch|catchret|cleanupret)\b", line)]
        require(len(terminators) == 1, "unrecognised CFG terminator")
        tail = instructions[terminators[0]:]
        if tail[0].startswith("switch "):
            require(re.fullmatch(r"switch i32 [^,]+, label %[\w.]+ \[", tail[0]) and tail[-1] == "]" and
                    all(re.fullmatch(r"i32 -?\d+, label %[\w.]+", x) for x in tail[1:-1]), "unrecognised switch")
        else:
            require(len(tail) == 1 and re.fullmatch(
                r"br (?:label %[\w.]+|i1 [^,]+, label %[\w.]+, label %[\w.]+)|ret i32 [\w%.-]+|unreachable",
                tail[0]), "unrecognised terminator")
        edges[b] = re.findall(r"label %([\w.]+)", " ".join(tail))
        require(all(s in blocks for s in edges[b]), "unknown successor")
    remove = set()
    evidence = {}
    for ring in rings:
        name = "%" + ring + "_ring_"
        args = f"ptr {name}head, ptr {name}times, ptr {name}values, "
        push = re.compile(r"  call void @vu_flag_push\(" + re.escape(args) + r"i32 [^,]+, i32 [^,)]+\)")
        read = re.compile(r"  %[\w.]+ = call i32 @vu_flag_read\(" + re.escape(args) + r"i32 [^,)]+\)")
        events = {b: [] for b in blocks}
        init = []
        for b, indices in blocks.items():
            for i in indices:
                line = lines[i]
                if name not in line:
                    continue
                if push.fullmatch(line):
                    events[b].append((i, "push"))
                elif read.fullmatch(line):
                    events[b].append((i, "read"))
                elif b == "entry":
                    init.append(i)
                else:
                    raise ValueError("unexpected flag ring alias or access: " + line)
        # Every slot initially contains the same value and timestamp. The
        # chronological sequence of the last eight writes is sufficient.
        expected = [f"  {name}head = alloca i32, align 4", f"  {name}times = alloca [8 x i32], align 4",
                    f"  {name}values = alloca [8 x i32], align 4", f"  store i32 0, ptr {name}head, align 4",
                    f"  store [8 x i32] zeroinitializer, ptr {name}times, align 4"]
        require(len(init) == 6 and [lines[i] for i in init[:5]] == expected, "unknown ring initialization")
        i = init[-1]
        splat = re.fullmatch(r"  store <8 x i32> (%\w+), ptr " + re.escape(name) + r"values, align 4", lines[i])
        require(splat and i >= 3, "unknown ring initial value")
        val = re.fullmatch(r"  (%\w+) = load i32, ptr %" + ring + r", align 4", lines[i-3])
        lane = re.fullmatch(r"  (%\w+) = insertelement <8 x i32> poison, i32 (%\w+), i32 0", lines[i-2])
        shuffle = re.fullmatch(r"  (%\w+) = shufflevector <8 x i32> (%\w+), <8 x i32> poison, <8 x i32> zeroinitializer", lines[i-1])
        require(val and lane and shuffle and val[1] == lane[2] and lane[1] == shuffle[2] and shuffle[1] == splat[1],
                "nonuniform ring initialization")
        dead = dead_writes(blocks, edges, events)
        remove.update(dead)
        evidence[ring] = {"pushes": sum(op == "push" for e in events.values() for _, op in e),
                          "reads": sum(op == "read" for e in events.values() for _, op in e),
                          "removed": len(dead)}
    return source[:entry.end()] + "\n".join(line for i, line in enumerate(lines) if i not in remove) + source[end:], evidence
