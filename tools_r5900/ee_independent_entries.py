#!/usr/bin/env python3
"""Experimental independent EE entry wrappers; one canonical IR body per owner."""
import re

ENTRY = re.compile(
    r"^define i32 @(?P<symbol>ee_fn_[0-9a-f]{8})\(ptr %cpu, ptr %rt\) \{\n"
    r"entry:\n(?P<allocas>(?:  %[A-Za-z0-9_]+ = alloca [^\n]+\n)*)"
    r"  %t0 = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 6\n"
    r"  %t1 = load i32, ptr %t0\n"
    r"  switch i32 %t1, label %dispatch_unknown \[\n(?P<cases>.*?)^  \]\n",
    re.M | re.S)


def require(ok, message):
    if not ok:
        raise ValueError(message)


def wrapper_name(entry):
    return f"ee_independent_{entry:08x}"


def transform(source, owner, entries, policy):
    """Preserve original case table/body; pass an explicit selector to it.

    Guarded entries fall back to the canonical function for unexpected PCs.
    'shared' prohibits body inlining; 'inline' permits constant-selector
    specialisation through alwaysinline, potentially increasing native size.
    Neither creates a new metadata owner or skips any guest instructions.
    """
    require(policy in ("shared", "inline") and entries and len(entries) == len(set(entries)),
            "invalid independent entry policy")
    source = source.replace("\r\n", "\n")
    matches = list(ENTRY.finditer(source))
    require(len(matches) == 1, "unsupported EE entry layout")
    match = matches[0]
    symbol = f"ee_fn_{owner:08x}"
    require(match["symbol"] == symbol, "owner symbol differs")
    end = source.index("\n}", match.end()) + 2
    body = source[match.end():end]
    require(not re.search(r"%t[01]\b", body), "entry selector SSA escapes entry switch")
    cases = dict((int(pc), label) for pc, label in
                 re.findall(r"^    i32 (\d+), label %([A-Za-z0-9_]+)$", match["cases"], re.M))
    require(0 in cases and owner in cases and cases[0] == cases[owner] and
            all(pc != 0 and pc in cases for pc in entries) and
            len(cases) == len(match["cases"].splitlines()), "invalid or missing entry case")
    internal = symbol + "_entry_body"
    require(internal not in source and not any(wrapper_name(pc) in source for pc in entries),
            "entry symbols already exist")
    attribute = "noinline" if policy == "shared" else "alwaysinline"
    replacement = (f"define internal i32 @{internal}(ptr %cpu, ptr %rt, i32 %selector) {attribute} {{\n"
                   "entry:\n" + match["allocas"] +
                   "  switch i32 %selector, label %dispatch_unknown [\n" +
                   match["cases"] + "  ]\n" + body)
    replacement += (f"\n\ndefine i32 @{symbol}(ptr %cpu, ptr %rt) {{\nentry:\n"
                    "  %pc_ptr = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 6\n"
                    "  %pc = load i32, ptr %pc_ptr\n"
                    f"  %result = tail call i32 @{internal}(ptr %cpu, ptr %rt, i32 %pc)\n"
                    "  ret i32 %result\n}")
    for pc in sorted(entries):
        replacement += (f"\n\ndefine i32 @{wrapper_name(pc)}(ptr %cpu, ptr %rt) {{\nentry:\n"
                        "  %pc_ptr = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 6\n"
                        "  %pc = load i32, ptr %pc_ptr\n"
                        f"  %matches = icmp eq i32 %pc, {pc}\n"
                        "  br i1 %matches, label %selected, label %fallback\nselected:\n"
                        f"  %result = tail call i32 @{internal}(ptr %cpu, ptr %rt, i32 {pc})\n"
                        "  ret i32 %result\nfallback:\n"
                        f"  %ordinary = tail call i32 @{symbol}(ptr %cpu, ptr %rt)\n"
                        "  ret i32 %ordinary\n}")
    return source[:match.start()] + replacement + source[end:]


def dispatch_source(source, targets):
    """Keep canonical dispatch table and ee_game_run intact.

    Resolve only after the existing lookup establishes the expected owner.
    Owner export recognizes the guarded wrapper only for its exact PC.
    """
    source = source.replace("\r\n", "\n")
    declarations = "".join(
        f'extern "C" std::uint32_t {wrapper_name(pc)}(ee::s_ee_cpu_state*, ee::s_ee_runtime*);\n'
        for pc, _ in targets)
    marker = 'extern "C" EE_GAME_EXPORT ee::t_ee_translated_entry ee_game_resolve_entry('
    require(source.count(marker) == 1, "resolve declaration differs")
    source = source.replace(marker, declarations + "\n" + marker, 1)
    old = "    return ee::ee_resolve_dispatch_entry(g_dispatch_table, g_index, guest_pc);"
    require(source.count(old) == 1, "resolve body differs")
    rows = "".join(
        f"    case 0x{pc:08x}u:\n"
        f"        if (ordinary == &ee_fn_{owner:08x})\n"
        "        {\n"
        f"            return &{wrapper_name(pc)};\n"
        "        }\n        break;\n" for pc, owner in targets)
    source = source.replace(old,
        "    const auto ordinary = ee::ee_resolve_dispatch_entry(g_dispatch_table, g_index, guest_pc);\n"
        "    switch (guest_pc)\n    {\n" + rows +
        "    default: break;\n    }\n    return ordinary;", 1)
    old = "    return ee::ee_resolve_dispatch_owner_vaddr(g_dispatch_table, g_index, guest_pc, entry);"
    require(source.count(old) == 1, "owner resolver differs")
    rows = "".join(
        f"    if (guest_pc == 0x{pc:08x}u && entry == &{wrapper_name(pc)})\n"
        "    {\n"
        f"        entry = &ee_fn_{owner:08x};\n"
        "    }\n" for pc, owner in targets)
    return source.replace(old, rows + old, 1)
