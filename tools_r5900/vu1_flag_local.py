"""Localize architectural VU1 flags under the private native ABI v20 contract."""
import hashlib
import re

FLAGS = ("mac", "status", "clip")
Q_HELPERS = {
    "vu_q_sync": "477e69290a015104e2c61da23c12cd87438c0eb42d7b0eb73d1bb09b4c341549",
    "vu_q_wait": "3d4140fcdf3d1590ad6c72498053b0385c297acd0a21bf6fcfce49740557f77e",
}
ABI_ARGS = ("ptr %vi, ptr %i, ptr %tpc, i32 %top, i32 %itop, ptr %vf, ptr %q, "
            "ptr %mac, ptr %status, ptr %data, ptr %cycles_out, ptr %last_pc_out, "
            "ptr %acc, ptr %clip, ptr %kick, ptr %kick_context, ptr %p, ptr %r, "
            "ptr %efu, ptr %acc_overflow")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def transform(source):
    # Runtime supplies separate private state members. XGKICK sees only data
    # and packet output; EFU receives scalar values. Neither observes flags.
    source = source.replace("\r\n", "\n")
    for name, digest in Q_HELPERS.items():
        matches = list(re.finditer(r"define internal void @" + name + r"\(.*?\n}", source, re.S))
        require(len(matches) == 1 and hashlib.sha256(matches[0].group().encode()).hexdigest() == digest,
                "Q helper semantics changed: " + name)
    entry = re.search(r"(?m)^define dso_local (?:hidden |dllexport )?i32 @ee_vu1_program(?:_\d+)?\(" +
                      re.escape(ABI_ARGS) + r"\) \{\nentry:\n", source)
    require(entry, "unexpected VU1 native ABI or entry")
    end = source.index("\n}", entry.end())
    body = source[entry.end():end]
    require("%flag_local_" not in body, "flag locals already present")
    counts = {flag: {"loads": 0, "stores": 0, "q_calls": 0} for flag in FLAGS}
    returns = 0
    lines = []
    for line in body.splitlines():
        for flag in FLAGS:
            token = r"%" + flag + r"(?![\w.$-])"
            if not re.search(token, line):
                continue
            if re.fullmatch(r"  %\w+ = load i32, ptr %" + flag + r", align 4", line):
                counts[flag]["loads"] += 1
            elif re.fullmatch(r"  store i32 [^,]+, ptr %" + flag + r", align 4", line):
                counts[flag]["stores"] += 1
            elif flag == "status" and re.fullmatch(
                    r"  call void @vu_q_(?:sync|wait)\(ptr %q, ptr %q_ready, ptr %q_pending, ptr %status, ptr %q_pending_flags, (?:i32 %\w+|ptr %cycle)\)", line):
                counts[flag]["q_calls"] += 1
            else:
                raise ValueError("unexpected architectural flag use: " + line)
            line = re.sub(token, "%flag_local_" + flag, line)
        if re.match(r"\s*ret\b", line):
            require(re.fullmatch(r"  ret i32 (?:%\w+|\d+)", line), "unexpected return")
            for flag in FLAGS:
                final = f"%flag_local_{flag}_out_{returns}"
                lines.extend((f"  {final} = load i32, ptr %flag_local_{flag}, align 4",
                              f"  store i32 {final}, ptr %{flag}, align 4"))
            returns += 1
        lines.append(line)
    require(returns == 2 and all(c["loads"] for c in counts.values()), "unexpected flag or return inventory")
    init = []
    for flag in FLAGS:
        init.extend((f"  %flag_local_{flag} = alloca i32, align 4",
                     f"  %flag_local_{flag}_in = load i32, ptr %{flag}, align 4",
                     f"  store i32 %flag_local_{flag}_in, ptr %flag_local_{flag}, align 4"))
    return source[:entry.end()] + "\n".join(init + lines) + source[end:], {"flags": counts, "returns": returns}
