#!/usr/bin/env python3
"""P33: canonical direct GPR addresses without changing architectural accesses."""
import re

GEP = re.compile(
    r"(?m)^  (%[A-Za-z_][A-Za-z0-9_.]*) = getelementptr %ee_cpu_state, "
    r"ptr %cpu, i32 0, i32 0, i32 ([0-9]+), i32 ([01])\n")
TOKEN = re.compile(r"%[A-Za-z_][A-Za-z0-9_.]*")
ENTRY = re.compile(r"(?m)^define i32 @ee_fn_([0-9a-f]{8})\(ptr %cpu, ptr %rt\) \{\nentry:\n")


def canonicalize(source, owner):
    """Hoist only non-inbounds constant GEPs, never loads, stores or calls.

    A single address definition dominates all switch entries and loop resumes.
    LLVM remains responsible for memory dependence and register promotion.
    No alias attributes, speculative accesses or deferred writebacks are added.
    """
    source = source.replace("\r\n", "\n")
    entries = list(ENTRY.finditer(source))
    if len(entries) != 1 or int(entries[0][1], 16) != owner:
        raise ValueError("unexpected guest entry signature")
    entry = entries[0]
    end = source.find("\n}", entry.end())
    if end < 0 or "%p33_gpr_" in source:
        raise ValueError("unexpected guest body or canonical name collision")
    body = source[entry.end():end]
    matches = list(GEP.finditer(body))
    if not matches or any(not 0 <= int(m[2]) < 32 for m in matches):
        raise ValueError("invalid direct GPR address inventory")
    names = {(int(m[2]), int(m[3])): f"%p33_gpr_{int(m[2])}_{int(m[3])}"
             for m in matches}
    replacements = {m[1]: names[int(m[2]), int(m[3])] for m in matches}
    if len(replacements) != len(matches):
        raise ValueError("duplicate GPR SSA definitions")
    # Only named SSA tokens are substituted, not partial names or constants.
    body = GEP.sub("", body)
    body = TOKEN.sub(lambda m: replacements.get(m[0], m[0]), body)
    prefix = "".join(
        f"  {name} = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 0, i32 {reg}, i32 {lane}\n"
        for (reg, lane), name in sorted(names.items()))
    return (source[:entry.end()] + prefix + body + source[end:],
            {"original_geps": len(matches), "canonical_geps": len(names)})
