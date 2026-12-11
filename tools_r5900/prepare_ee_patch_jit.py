#!/usr/bin/env python3
"""Prepare a bounded, isolated executable-patch JIT replacement inventory.

Preflight is non-executing by default. Explicit --execute uses a verified
original AOT library and a temporary replacement generation. Only timing-0 boot and timing-1 VSync
executable patches preserving instruction and dispatch ownership are supported.
"""
import argparse
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import time

import run_game
import shared_ee_ir as shared_ir
from audit_ps2_patch_gameplay import production_inventory
from ee_jit_discovery import DiscoveryJournal
from ee_live_jit import stage_miss
from project_ps2_patches import identity, projection_report
from r5900_layout import RUNTIME_DIR, WORKSPACE_DIR, canonical_ee, game_identity
from common.ps2_patches import discover_pnach, parse_pnach
from ps2_patch_catalogue import partition_mixed_selection
from ee_patch_structure import certified_structure, certify_split_record


def pcs(function, key):
    values = [int(value, 0) for value in function[key]]
    if len(values) != len(set(values)) or any(
            value <= 0 or value > 0xfffffffc or value & 3 for value in values):
        raise ValueError(f"invalid {key} inventory")
    return set(values)


def owner_inventory(metadata):
    functions = metadata["functions"]
    if len(functions) != metadata["function_count"]:
        raise ValueError("incomplete AOT metadata")
    owners, all_blocks, all_words = {}, {}, {}
    for function in functions:
        entry = int(function["vaddr"], 0)
        words = pcs(function, "owned_instruction_pcs")
        blocks = pcs(function, "block_pcs")
        if (entry in owners or len(words) != function["insn_count"] or
                entry not in blocks or not blocks <= words):
            raise ValueError("incomplete or duplicate AOT owner")
        owners[entry] = (function, words, blocks)
        for block in blocks:
            all_blocks.setdefault(block, set()).add(entry)
        for word in words:
            all_words.setdefault(word, set()).add(entry)
    return owners, all_blocks, all_words


# A writable executable load segment is not proof of code or data.
# The manifest contains explicitly audited data tables keyed by original ELF
# SHA256; original word values and complete native ownership are checked below.
def known_file_data_words(elf_sha256):
    path = WORKSPACE_DIR / "common" / "ps2_patch_data_words.json"
    manifest = json.loads(path.read_text(encoding="utf-8"))
    if manifest.get("schema") != "ps2-file-data-words-v1":
        raise ValueError("invalid file-backed data manifest")
    image = manifest["images"].get(elf_sha256)
    if image is None:
        return {}
    words = {}
    for address, word in image["original_words"].items():
        pc, value = int(address, 0), int(word, 0)
        if pc in words or not 0 < pc < 0x02000000 or pc & 3 or not 0 <= value <= 0xffffffff:
            raise ValueError("invalid file-backed data manifest word")
        words[pc] = value
    return words


def certified_file_data(receipt, inventory):
    """Only known retail data words, authenticated against the full AOT inventory."""
    known_words = known_file_data_words(receipt.get("original_elf", {}).get("sha256"))
    if not known_words:
        return set()
    _, all_blocks, all_words = inventory
    masks = {int(span["address"], 0): int(span["byte_mask"], 0)
             for span in receipt.get("executable_spans", ())}
    result = set()
    for row in receipt["writes"]:
        pc = int(row["address"], 0)
        if pc not in known_words:
            continue
        if (row["timing"] != 1 or row["status"] != "file_backed" or
                row.get("executable") is not True or
                masks.get(pc) != 0xffffffff or
                int(row["old_word"], 0) != known_words[pc] or
                pc in all_words or pc in all_blocks):
            raise ValueError(f"retail file-backed data word 0x{pc:08X} fails identity or code ownership")
        result.add(pc)
    return result


def replacement_owners(metadata, receipt, *, inventory=None, allow_injected=False,
                       certified_missing=()):
    writes = receipt["writes"]
    if not writes or any(row["timing"] not in (0, 1) or
                         row["status"] != "file_backed" or
                         row.get("executable") is not True for row in writes):
        raise ValueError("only file-backed timing-0/1 executable patches supported")
    changed = {int(row["address"], 0) for row in writes
               if int(row["old_word"], 0) != int(row["new_word"], 0)}
    if not changed:
        raise ValueError("no changed instruction words")
    owners, all_blocks, all_words = (owner_inventory(metadata) if inventory is None else inventory)
    missing = changed - all_words.keys() - set(certified_missing)
    if missing and (not allow_injected or any(
            int(row["old_word"], 0) != 0 for row in writes
            if int(row["address"], 0) in missing)):
        raise ValueError("patch includes unowned executable words: " +
                         ", ".join(f"0x{pc:08x}" for pc in sorted(missing)))
    affected = set().union(*(all_words.get(pc, set()) for pc in changed))
    if len(affected) > 128:
        raise ValueError("replacement owner budget exceeded")
    for entry in affected:
        function, words, blocks = owners[entry]
        if function["unsupported_count"] != 0:
            raise ValueError("affected owner contains unsupported instructions")
        if any(all_blocks[block] != {entry} for block in blocks):
            raise ValueError("shared dispatch ownership requires a later patch gate")
    return [owners[entry] for entry in sorted(affected)]


def audit_group_ownership(data, patch, metadata, names=()):
    """Report conservative eligibility; never infer code from a load segment alone."""
    from common.elf_patch_projection import load_segments
    from ps2_patch_catalogue import classify_group

    segments, _ = load_segments(data)
    inventory = owner_inventory(metadata)
    _, all_blocks, all_words = inventory
    available = [group.name for group in patch.groups]
    if len(names) != len(set(names)) or set(names) - set(available):
        raise ValueError("unknown or duplicate audit groups; available: " + ", ".join(available))

    def fmt(pc):
        return f"0x{pc:08X}"

    def nearby(pc):
        result = []
        for address in range(max(0, pc - 32), min(0x100000000, pc + 36), 4):
            matches = [s for s in segments if s.address <= address and
                       address + 4 <= s.address + s.filesz and s.flags & 1]
            if len(matches) != 1:
                continue
            segment = matches[0]
            offset = segment.offset + address - segment.address
            result.append({"address": fmt(address),
                           "original_word": fmt(int.from_bytes(data[offset:offset + 4], "little")),
                           "instruction_owners": [fmt(x) for x in sorted(all_words.get(address, ()))],
                           "dispatch_owners": [fmt(x) for x in sorted(all_blocks.get(address, ()))]})
        return result

    groups = []
    for group in patch.groups:
        kind = classify_group(data, segments, patch, group)
        row = {"name": group.name, "kind": kind, "write_count": len(group.writes)}
        groups.append(row)
        if names and group.name not in names:
            continue
        row["ownership_eligible"] = False
        if kind not in ("executable", "mixed"):
            row["reason"] = "not a supported executable or mixed selection"
            continue
        try:
            code_patch, ram_writes, mixed = partition_mixed_selection(data, patch, [group.name], [])
            receipt, _ = projection_report(data, code_patch, [group.name],
                                           normalize=True, project=False)
            file_data = certified_file_data(receipt, inventory)
            row["file_backed_data_words"] = [fmt(pc) for pc in sorted(file_data)]
            row["ram_words"] = [{"address": fmt(w.address), "width": w.width,
                                 "value": fmt(w.value),
                                 "instruction_owners": sorted({fmt(owner)
                                     for pc in range(w.address & ~3, (w.address + w.width + 3) & ~3, 4)
                                     for owner in all_words.get(pc, ())})}
                                for w in ram_writes]
            code_receipt = dict(receipt, writes=[w for w in receipt["writes"]
                                                if int(w["address"], 0) not in file_data])
            details = []
            for write in receipt["writes"]:
                pc = int(write["address"], 0)
                changed = write["old_word"] != write["new_word"]
                word_owners = sorted(all_words.get(pc, ()))
                detail = dict(write, changed=changed,
                              instruction_owners=[fmt(x) for x in word_owners],
                              dispatch_owners=[fmt(x) for x in sorted(all_blocks.get(pc, ()))])
                if changed and not word_owners:
                    detail["nearby_original_words"] = nearby(pc)
                details.append(detail)
            row["normalized_words"] = details
            row["unowned_changed_words"] = [item["address"] for item in details
                                            if item["changed"] and not item["instruction_owners"]]
            affected = set().union(*(all_words.get(int(w["address"], 0), set())
                                     for w in code_receipt["writes"]
                                     if w["old_word"] != w["new_word"]))
            owners = inventory[0]
            row["original_owner_inventory"] = [
                {"entry": fmt(entry), "instruction_pcs": [fmt(pc) for pc in sorted(owners[entry][1])],
                 "block_pcs": [fmt(pc) for pc in sorted(owners[entry][2])],
                 "unsupported_count": owners[entry][0]["unsupported_count"]}
                for entry in sorted(affected)]
            selected = replacement_owners(metadata, code_receipt, inventory=inventory,
                                          allow_injected=True)
            row["replacement_owners"] = [fn["vaddr"] for fn, _, _ in selected]
            row["ownership_eligible"] = True
        except (ValueError, KeyError) as error:
            row["reason"] = str(error)
    return groups


def direct_target(pc, word, opcode):
    return (((pc + 4) & 0xf0000000) | ((word & 0x03ffffff) << 2)
            if word >> 26 == opcode else None)


def straight_injected_word(value, *, wrapper=False):
    """Bounded arithmetic/data-movement instruction, never a control transfer or RA write."""
    op = value >> 26
    if op in (9, 13, 15):
        return (value >> 16) & 31 != 31
    if op == 0:
        fn, rd = value & 63, (value >> 11) & 31
        if fn in (0, 2, 3, 18, 24, 26, 33, 35):
            return rd != 31
        return False
    if not wrapper and op == 49:  # LWC1
        return True
    if not wrapper and op == 17:
        return (((value >> 21) & 31) == 4 or
                (((value >> 21) & 31) == 16 and (value & 63) in (0, 1, 2)))
    return False


def validate_zero_span(rows, extra, all_words, target, *, borrowed=()):
    borrowed = set(borrowed)
    if borrowed and extra != borrowed:
        raise ValueError("borrowed trampoline does not cover the certified span")
    if (not extra or target != min(extra) or len(extra) < 3 or len(extra) > 64 or
            extra != set(range(target, max(extra) + 4, 4)) or
            any(pc not in rows or rows[pc]["timing"] != 1 or
                (pc not in borrowed and (pc in all_words or int(rows[pc]["old_word"], 0) != 0))
                for pc in extra)):
        raise ValueError("injected code is not an explicitly patched unowned zero span")


def injected_span(rows, extra, all_words, target, resume, *, wrapper=False, borrowed=()):
    """Explicit bounded, originally zero, straight-line J-tail caves."""
    validate_zero_span(rows, extra, all_words, target, borrowed=borrowed)
    tail = max(extra) - 4
    word = lambda pc: int(rows[pc]["new_word"], 0)
    if direct_target(tail, word(tail), 2) != resume or (
            word(tail + 4) != 0 and (wrapper or not straight_injected_word(word(tail + 4)))):
        raise ValueError("injected code does not have the expected J tail and certified delay slot")
    if any(not straight_injected_word(word(pc), wrapper=wrapper) for pc in extra if pc < tail):
        raise ValueError("injected code contains a non-certified prefix instruction")


def certify_conditional_wrapper(record, entry, calls, rows, inventory):
    """Prove a two-tail forward branch whose predicate is a bitmask of JAL's RA.

    The original targets stay independently dispatchable. Only new cave
    blocks can be published; all other original ownership remains intact.
    """
    owners, all_blocks, all_words = inventory
    targets = {target for _, target in calls}
    if len(calls) != 2 or len(targets) != 2:
        raise ValueError("ambiguous injected call target: expected exactly two distinct original callees")
    original_words = set().union(*(owners[target][1] for target in targets))
    original_blocks = set().union(*(owners[target][2] for target in targets))
    actual_words = {pc for pc, _ in record["words"]}
    actual_blocks = set(record["blocks"])
    if not original_words <= actual_words or not original_blocks <= actual_blocks:
        raise ValueError("conditional wrapper does not retain both original callees")
    extra = actual_words - original_words
    validate_zero_span(rows, extra, all_words, entry)
    word = lambda pc: int(rows[pc]["new_word"], 0)
    branches = [pc for pc in sorted(extra) if word(pc) >> 26 in (4, 5)]
    if len(branches) != 1:
        raise ValueError("conditional wrapper requires exactly one forward BEQ/BNE")
    branch = branches[0]
    if branch - 4 not in extra:
        raise ValueError("conditional wrapper lacks RA predicate")
    predicate, instruction = word(branch - 4), word(branch)
    reg = (predicate >> 16) & 31
    mask = predicate & 0xffff
    if (predicate >> 26 != 12 or (predicate >> 21) & 31 != 31 or
            reg in (0, 31) or mask == 0 or (instruction >> 21) & 31 != reg or
            (instruction >> 16) & 31 != 0):
        raise ValueError("conditional wrapper branch is not controlled by ANDI of RA")
    offset = instruction & 0xffff
    if not 0 < offset < 0x8000:
        raise ValueError("conditional wrapper requires a forward branch")
    taken, fallthrough = branch + 4 + 4 * offset, branch + 8
    if not fallthrough < taken <= max(extra) - 4 or taken - 8 < fallthrough:
        raise ValueError("conditional wrapper branch leaves its bounded cave")
    first_tail, second_tail = taken - 8, max(extra) - 4
    first_target = direct_target(first_tail, word(first_tail), 2)
    second_target = direct_target(second_tail, word(second_tail), 2)
    if ({first_target, second_target} != targets or
            word(first_tail + 4) != 0 or word(second_tail + 4) != 0):
        raise ValueError("conditional wrapper tail destinations differ from original callees")
    excluded = {branch - 4, branch, first_tail, first_tail + 4, second_tail, second_tail + 4}
    if any(not straight_injected_word(word(pc), wrapper=True) for pc in extra - excluded):
        raise ValueError("conditional wrapper contains a non-certified arithmetic instruction")
    for source, target in calls:
        nonzero = bool((source + 8) & mask)
        branch_taken = nonzero if instruction >> 26 == 5 else not nonzero
        if (second_target if branch_taken else first_target) != target:
            raise ValueError("conditional wrapper RA predicate redirects a call to the wrong original callee")
    expected = {entry, taken, fallthrough}
    if actual_blocks != original_blocks | expected or expected & all_blocks.keys():
        raise ValueError("conditional wrapper dispatch coverage differs")
    return expected


def certify_replacement(entry, record, original_words, original_blocks, rows, inventory,
                        *, allow_injected, structure=None):
    _, all_blocks, all_words = inventory
    actual_words = {pc for pc, _ in record["words"]}
    actual_blocks = set(record["blocks"])
    if not original_words <= actual_words or not original_blocks <= actual_blocks:
        raise ValueError(f"patched owner 0x{entry:08x} loses original instruction or dispatch ownership")
    extra = actual_words - original_words
    new_blocks = actual_blocks - original_blocks
    if not extra and not new_blocks:
        return set()
    if not allow_injected:
        raise ValueError(f"patched owner 0x{entry:08x} changes instruction or dispatch ownership")
    candidates = []
    for pc in original_words & rows.keys():
        row = rows[pc]
        target = direct_target(pc, int(row["new_word"], 0), 2)
        if target in extra and int(row["old_word"], 0) != int(row["new_word"], 0):
            candidates.append((pc, target))
    if len(candidates) != 1:
        raise ValueError("expanded owner requires one direct injection redirection")
    source, target = candidates[0]
    resume = source + 8
    borrowed = (structure["borrowed"] if structure and
                entry == structure["hook_owner"] and source == structure["hook_pc"] else set())
    injected_span(rows, extra, all_words, target, resume, borrowed=borrowed)
    displaced = int(rows[source]["old_word"], 0)
    replacement = int(rows[target]["new_word"], 0)
    # A fade hook may replace the displaced LUI's immediate rather than
    # replay its obsolete constant; its destination register must match.
    retains_instruction = (displaced == replacement or
                           displaced >> 26 == 15 and displaced >> 16 == replacement >> 16)
    if (resume not in original_words or new_blocks != {target, resume} or
            any(pc in all_blocks for pc in new_blocks) or not retains_instruction):
        raise ValueError("trampoline must retain the displaced instruction and original continuation")
    return new_blocks


def wrapper_candidates(rows, inventory, changed):
    owners, all_blocks, all_words = inventory
    calls = {}
    for source in sorted(changed & all_words.keys()):
        row = rows[source]
        old_target = direct_target(source, int(row["old_word"], 0), 3)
        target = direct_target(source, int(row["new_word"], 0), 3)
        if old_target is None or target is None or target == old_target or target in all_words:
            continue
        if (target not in rows or old_target not in owners or
                all_blocks.get(old_target) != {old_target} or
                len(all_words[source]) != 1):
            raise ValueError("injected call does not redirect a uniquely owned original callee")
        function, words, blocks = owners[old_target]
        if (function["unsupported_count"] != 0 or words & changed or
                any(all_blocks[pc] != {old_target} for pc in blocks)):
            raise ValueError("wrapper callee is not unchanged and independently dispatchable")
        calls.setdefault(target, []).append((source, old_target))
    # Preserve the original single-target representation; multiple distinct
    # callees require an independent bounded conditional certificate.
    return {entry: sites[0][1] if len({target for _, target in sites}) == 1 else tuple(sites)
            for entry, sites in calls.items()}


def certify_wrapper(record, entry, old_target, rows, inventory):
    if isinstance(old_target, tuple):
        return certify_conditional_wrapper(record, entry, old_target, rows, inventory)
    owners, all_blocks, all_words = inventory
    _, original_words, original_blocks = owners[old_target]
    actual_words = {pc for pc, _ in record["words"]}
    actual_blocks = set(record["blocks"])
    if not original_words <= actual_words or actual_blocks != original_blocks | {entry}:
        raise ValueError("injected wrapper does not retain the complete original callee")
    injected_span(rows, actual_words - original_words, all_words, entry, old_target, wrapper=True)
    if entry in all_blocks:
        raise ValueError("injected wrapper dispatch collides with original AOT")
    # Publish the wrapper's new root only. Existing callee PCs still
    # dispatch to original AOT; the wrapper IR includes the unchanged body.
    return {entry}


def restrict_plan(record, blocks):
    words = record["words"]
    entry = record["entry"]
    plan = record["plan"]
    plan.write_text("EE_JIT_V1\n" + f"{entry} {len(words)} {len(blocks)}\nee_fn_{entry:08x}\n" +
                    "".join(f"{pc} {word}\n" for pc, word in words) +
                    "".join(f"{pc}\n" for pc in sorted(blocks)),
                    encoding="ascii", newline="\n")
    record["blocks"] = sorted(blocks)
    record["plan_sha256"] = hashlib.sha256(plan.read_bytes()).hexdigest()


def certify_case_pair(original, projected, owner, changed, rows, inventory):
    _, all_blocks, all_words = inventory
    old, new = dict(original["words"]), dict(projected["words"])
    blocks = set(original["blocks"])
    if (original["entry"] != projected["entry"] or set(old) != set(new) or
            blocks != set(projected["blocks"])):
        raise ValueError("jump-table case CFG differs")
    delta = {pc for pc in old if old[pc] != new[pc]}
    if (not delta <= changed or delta & all_words.keys() or
            any(all_words.get(pc, set()) - {owner} for pc in old) or
            any(all_blocks.get(pc, set()) - {owner} for pc in blocks)):
        raise ValueError("jump-table case overlaps unrelated AOT or changed owned code")
    if any(old[pc] != int(rows[pc]["old_word"], 0) or
           new[pc] != int(rows[pc]["new_word"], 0) for pc in delta):
        raise ValueError("jump-table case patch identity differs")
    return blocks - all_blocks.keys(), delta


def select_covering_table(tables, missing, lift_original):
    """Use actual original instruction coverage, not nearby target addresses.

    Reject partial and ambiguous ownership rather than choose a table by
    address or ordering. Every plausible candidate must be inspected.
    """
    if len(tables) > 16 or len({entry for table in tables
                                for entry in table["unowned_targets"]}) > 128:
        raise ValueError("jump-table candidate probe budget exceeded")
    matches = []
    diagnostics = []
    for table in tables:
        roots = set(table["unowned_targets"])
        if not roots or len(roots) > 32:
            raise ValueError(f"jump-table target budget exceeded at 0x{table['guard']:08x}")
        covered = set()
        for entry in sorted(roots):
            record = lift_original(entry)
            if record["entry"] != entry or entry not in record["blocks"]:
                raise ValueError(f"invalid original table case at 0x{entry:08x}")
            covered.update(pc for pc, _ in record["words"] if pc in missing)
        diagnostics.append(f"0x{table['guard']:08x}: "
                           + (", ".join(f"0x{pc:08x}" for pc in sorted(covered)) or "none"))
        if covered:
            matches.append((table, covered))
    if len(matches) != 1 or matches[0][1] != missing:
        raise ValueError("expected one bounded jump table with complete original coverage; "
                         f"{len(tables)} candidates, {len(matches)} covering any missing word: "
                         + ("; ".join(diagnostics) or "none"))
    return matches[0][0]


def stage_table_cases(folder, original, projected, receipt, inventory, recomp, run, lift_cache=None):
    """Lift both arms of bounded, unchanged guarded JR tables into private storage.

    Preserve all original AOT PCs. Table entries are discovery evidence,
    not assumptions about future guest RAM values: JR still reads live RAM.
    """
    from common.elf_patch_projection import load_segments
    from probe_ee_patch_jit import bounded_absolute_tables
    if identity(original) != receipt["original_elf"]:
        raise ValueError("original ELF identity differs")
    owners, all_blocks, all_words = inventory
    rows = {int(row["address"], 0): row for row in receipt["writes"]}
    changed = {pc for pc, row in rows.items() if int(row["old_word"], 0) != int(row["new_word"], 0)}
    missing = {pc for pc in changed - all_words.keys()
               if int(rows[pc]["old_word"], 0) != 0}
    if not missing:
        return [], set()
    if len(missing) > 16:
        raise ValueError("jump-table missing word budget exceeded")
    segments, _ = load_segments(original)
    tables = []
    for owner in sorted(owners):
        for table in bounded_absolute_tables(original, segments, owner, inventory):
            roots = set(table["unowned_targets"])
            if not any(0 <= pc - target <= 0x1000 for pc in missing for target in roots):
                continue
            tables.append(table)
    original_image = folder / "original.elf"
    original_image.write_bytes(original)
    projected_image = folder / "projected.elf"
    before = DiscoveryJournal(folder / "unused-original-journal.json", original_image, {})
    after = DiscoveryJournal(folder / "unused-journal.json", projected_image, {})
    originals = {}
    lift = stage_miss if lift_cache is None else lift_cache.lift

    def lift_original(entry):
        if entry not in originals:
            originals[entry] = lift(folder / f"original-{entry:08x}", entry, recomp,
                                          original_image, folder / "unused-metadata.json", set(),
                                          before, run, shared_ir.module_path)
        return originals[entry]

    table = select_covering_table(tables, missing, lift_original)
    owner = table["owner"]
    roots = set(table["unowned_targets"])
    if table not in bounded_absolute_tables(projected, segments, owner, inventory):
        raise ValueError("covering jump-table guard, slots or identity differs")
    pending = []
    covered = set()
    for entry in sorted(roots):
        a = originals[entry]
        b = lift(folder / f"owner-{entry:08x}", entry, recomp,
                       projected_image, folder / "unused-metadata.json", set(),
                       after, run, shared_ir.module_path)
        blocks, delta = certify_case_pair(a, b, owner, changed, rows, inventory)
        if entry not in blocks:
            raise ValueError("missing jump-table root dispatch")
        covered.update(delta)
        pending.append((a, b, blocks))
    if covered != missing:
        raise ValueError("jump-table cases do not cover every missing original patch word")
    published = set()
    pairs = []
    for a, b, blocks in pending:
        entry = b["entry"]
        publish = (blocks - roots - published) | {entry}
        if len(publish) > 128:
            raise ValueError("jump-table case dispatch budget exceeded")
        restrict_plan(a, publish)
        restrict_plan(b, publish)
        published.update(publish)
        pairs.append((a, b, publish))
    return pairs, covered


def certify_boot_owners(receipt, records):
    """Boot owners must be independent from VSync changes and preserve dispatch."""
    phases = {int(row["address"], 0): row["timing"] for row in receipt["writes"]
              if int(row["old_word"], 0) != int(row["new_word"], 0)}
    boot = {pc for pc, phase in phases.items() if phase == 0}
    if not boot:
        if any(row["timing"] == 0 for row in receipt["writes"]):
            raise ValueError("boot selection has no changed boot words")
        return
    covered = set()
    for record in records:
        words = {pc for pc, _ in record["words"]} & phases.keys()
        boot_words = words & boot
        if not boot_words:
            continue
        if words != boot_words:
            boot_pcs = ", ".join(f"0x{pc:08X}" for pc in sorted(boot_words))
            vsync_pcs = ", ".join(f"0x{pc:08X}" for pc in sorted(words - boot_words))
            raise ValueError(
                f"boot and VSync changes share a compiled owner 0x{record['entry']:08X}: "
                f"boot=[{boot_pcs}], VSync=[{vsync_pcs}]")
        if (record["original_owner"] != record["entry"] or record["new_blocks"] or
                "original_pair" in record):
            raise ValueError("boot patches require unchanged dispatch ownership")
        covered.update(boot_words)
    if covered != boot:
        raise ValueError("boot patch ownership coverage differs")


def stage_replacements(folder, projected, receipt, metadata, recomp, run, *, allow_injected=False,
                       original=None, allow_jump_tables=False, lift_cache=None):
    """Re-lift precisely the affected owners; do not reuse original discovery."""
    inventory = owner_inventory(metadata)
    # Validate the receipt before attempting any isolated lifts.
    if not receipt['writes'] or any(row['timing'] not in (0, 1) or row['status'] != 'file_backed' or
                                    row.get('executable') is not True for row in receipt['writes']):
        raise ValueError('only file-backed timing-0/1 executable patches supported')
    file_data = certified_file_data(receipt, inventory)
    if file_data and not allow_injected:
        raise ValueError("file-backed data selections require restart-only Hybrid JIT")
    code_receipt = dict(receipt, writes=[row for row in receipt["writes"]
                                       if int(row["address"], 0) not in file_data])
    rows = {int(row["address"], 0): row for row in code_receipt["writes"]}
    changed = {pc for pc, row in rows.items() if int(row["old_word"], 0) != int(row["new_word"], 0)}
    structure = certified_structure(original, projected, code_receipt, inventory)
    if structure and not allow_injected:
        raise ValueError("structural rewrite requires restart-only Hybrid JIT")
    wrappers = wrapper_candidates(rows, inventory, changed) if allow_injected else {}
    folder.mkdir()
    image = folder / "projected.elf"
    image.write_bytes(projected)
    if identity(projected) != receipt["projected_elf"]:
        raise ValueError("projected ELF identity differs")
    pairs, certified = (stage_table_cases(folder, original, projected, code_receipt, inventory, recomp, run, lift_cache)
                        if allow_jump_tables else ([], set()))
    owners = replacement_owners(metadata, code_receipt, inventory=inventory, allow_injected=allow_injected,
                                certified_missing=certified)
    split_helpers = len(structure["roots"]) - 1 if structure else 0
    if len(owners) + len(wrappers) + len(pairs) + split_helpers > 128:
        raise ValueError("replacement owner budget exceeded")
    # Local word reader only; never persist these patched words in the
    # original discovery journal. The dummy metadata path has no cache.
    words = DiscoveryJournal(folder / "unused-journal.json", image, {})
    records = []
    covered, published = set(), set()

    lift_module = stage_miss if lift_cache is None else lift_cache.lift

    def lift(entry):
        return lift_module(folder / f"owner-{entry:08x}", entry, recomp,
                          image, folder / "unused-metadata.json", set(),
                          words, run, shared_ir.module_path)

    def append(record, original_owner, new_blocks, original_record=None):
        blocks = set(record["blocks"])
        if any(pc in file_data for arm in (record, original_record or {})
               for pc, _ in arm.get("words", ())):
            raise ValueError("file-backed data overlaps lifted instruction ownership")
        if published & blocks:
            raise ValueError("patch dispatch additions overlap")
        published.update(blocks)
        covered.update(pc for pc, _ in record["words"] if pc in changed)
        records.append({"entry": record["entry"], "words": record["words"],
                        "blocks": record["blocks"], "ir_sha256": record["ir_sha256"],
                        "plan_sha256": record["plan_sha256"], "original_owner": original_owner,
                        "new_blocks": sorted(new_blocks)})
        if original_record is not None:
            records[-1]["original_pair"] = {key: original_record[key] for key in
                                              ("words", "blocks", "plan_sha256", "ir_sha256")}
    for a, b, blocks in pairs:
        append(b, 0, blocks, a)

    for function, original_words, original_blocks in owners:
        entry = int(function["vaddr"], 0)
        if structure and entry == structure["owner"]:
            for root in sorted(structure["roots"]):
                record = lift(root)
                new_blocks = certify_split_record(record, root, structure, inventory)
                append(record, entry, new_blocks)
            continue
        record = lift(entry)
        new_blocks = certify_replacement(entry, record, original_words, original_blocks, rows,
                                         inventory, allow_injected=allow_injected, structure=structure)
        append(record, entry, new_blocks)
    for entry, old_target in sorted(wrappers.items()):
        record = lift(entry)
        new_blocks = certify_wrapper(record, entry, old_target, rows, inventory)
        restrict_plan(record, new_blocks)
        append(record, 0, new_blocks)
    retired, padding = {}, set()
    if structure:
        owner = structure["owner"]
        split = [r for r in records if r["original_owner"] == owner]
        if {r["entry"] for r in split} != structure["roots"].keys():
            raise ValueError("structural rewrite split roots differ")
        if structure["borrowed"]:
            hooks = [r for r in records if r["entry"] == structure["hook_owner"]]
            if len(hooks) != 1 or not structure["borrowed"] <= {pc for pc, _ in hooks[0]["words"]}:
                raise ValueError("structural rewrite borrowed tail was not lifted")
        padding = structure["padding"]
        if padding & patch_reserved_words(records):
            raise ValueError("structural rewrite padding is still executable")
        retired = {pc: owner for pc in structure["original_blocks"] - published}
        if owner in retired:
            raise ValueError("structural rewrite retires the original function entry")
        primary = next(r for r in split if r["entry"] == owner)
        primary["retired_blocks"] = sorted(retired)
        primary["retired_padding"] = sorted(padding)
        covered.update(padding & changed)
    if covered != changed:
        raise ValueError("patch includes uncovered changed instruction words: " +
                         ", ".join(f"0x{pc:08x}" for pc in sorted(changed - covered)))
    records.sort(key=lambda record: record["entry"])
    certify_boot_owners(receipt, records)
    expanded = bool(file_data or structure) or any(record["new_blocks"] for record in records)
    # V1 retains exact owners; V2/V3 carry new/paired dispatch entries.
    # V4 also declares disjoint authenticated file-backed data words.
    paired = any("original_pair" in record for record in records)
    magic = ("EE_PATCH_JIT_V5" if structure else "EE_PATCH_JIT_V4" if file_data else
             "EE_PATCH_JIT_V3" if paired else "EE_PATCH_JIT_V2" if expanded else "EE_PATCH_JIT_V1")
    body = magic + "\n" + str(len(records)) + "\n"
    for record in records:
        body += str(record["entry"])
        if expanded:
            new = record["new_blocks"]
            body += f" {record['original_owner']} {len(new)}"
            body += "".join(f" {pc}" for pc in new)
            if paired or file_data or structure:
                body += f" {int('original_pair' in record)}"
        body += "\n"
    if file_data or structure:
        body += str(len(file_data)) + "\n" + "".join(f"{pc}\n" for pc in sorted(file_data))
    if structure:
        body += str(len(retired)) + "\n" + "".join(f"{pc} {owner}\n" for pc, owner in sorted(retired.items()))
        body += str(len(padding)) + "\n" + "".join(f"{pc}\n" for pc in sorted(padding))
    (folder / "inventory.txt").write_text(body, encoding="ascii", newline="\n")
    masks = {int(span["address"], 0): int(span["byte_mask"], 0)
             for span in receipt["executable_spans"]}
    timed = any(row["timing"] == 0 for row in receipt["writes"])
    (folder / "vsync.txt").write_text(
        ("ps2-executable-vsync-v3\n" if timed else "ps2-executable-vsync-v2\n") +
        str(len(receipt["writes"])) + "\n" +
        "".join(f"{int(row['address'], 0):08x} {int(row['old_word'], 0):08x} "
                f"{int(row['new_word'], 0):08x} {masks[int(row['address'], 0)]:08x}" +
                (f" {row['timing']}" if timed else "") + "\n"
                for row in receipt["writes"]), encoding="ascii", newline="\n")
    return records


def stage_identity(folder, records):
    """Bind the exact private runner inputs to the authenticated lift."""
    files = {"inventory.txt": shared_ir.digest(folder / "inventory.txt"),
             "vsync.txt": shared_ir.digest(folder / "vsync.txt")}
    for record in records:
        arms = [(f"owner-{record['entry']:08x}", record)]
        if "original_pair" in record:
            arms.append((f"original-{record['entry']:08x}", record["original_pair"]))
        for owner, arm in arms:
            for name, key in (("plan.txt", "plan_sha256"), ("module.ll", "ir_sha256")):
                relative = f"{owner}/{name}"
                digest = shared_ir.digest(folder / relative)
                if digest != arm[key]:
                    raise ValueError("staged patch owner changed: " + relative)
                files[relative] = digest
    return files


STAGE_CACHE_SCHEMA = "ee-patch-jit-stage-cache-v2"

# Artifact-producing and inventory-verification dependencies, including
# local imports in isolated lifting and ownership certification.
STAGE_TOOLING = (
    "tools_r5900/prepare_ee_patch_jit.py",
    "tools_r5900/ee_live_jit.py",
    "tools_r5900/ee_jit_discovery.py",
    "tools_r5900/probe_ee_patch_jit.py",
    "tools_r5900/project_ps2_patches.py",
    "tools_r5900/ps2_patch_catalogue.py",
    "tools_r5900/ee_patch_structure.py",
    "common/ps2_patch_structural_rewrites.json",
    "tools_r5900/audit_ps2_patch_gameplay.py",
    "tools_r5900/audit_ps2_patch_ir.py",
    "tools_r5900/compare_ps2_patch_ir.py",
    "tools_r5900/audit_ee_entry_shadow.py",
    "tools_r5900/audit_ee_function_overlap.py",
    "tools_r5900/ee_ownership_binary.py",
    "tools_r5900/ee_discovery_evidence.py",
    "tools_r5900/run_game.py",
    "tools_r5900/shared_ee_ir.py",
    "tools_r5900/recovery_metrics.py",
    "tools_r5900/r5900_layout.py",
    "tools_r5900/resolve_ps2_boot.py",
    "common/elf_patch_projection.py",
    "common/ps2_patches.py",
    "common/ps2_patch_data_words.json",
)


def json_digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":"),
                                     ensure_ascii=True).encode("ascii")).hexdigest()


def stage_cache_identity(receipt, metadata, hashes, sources, recomp_hash, *, allow_injected,
                         allow_jump_tables):
    root = Path(__file__).resolve().parent.parent
    return {"schema": STAGE_CACHE_SCHEMA, "projection": receipt,
            "metadata": json_digest(metadata), "aot_ir": json_digest(hashes),
            "ir_sources": sources, "recompiler": recomp_hash,
            "allow_injected": allow_injected, "allow_jump_tables": allow_jump_tables,
            "tooling": {name: shared_ir.digest(root / name) for name in STAGE_TOOLING}}


def native_object_cache_key(native):
    # The bridge hashes exact module IR, symbol, LLVM version, target,
    # CPU/features, layout and optimization for each individual object.
    # Retain authenticated native ABI identity, not patch selection.
    return json_digest({"schema": "ee-orc-object-selection-independent-v1", "native": native})


def checked_stage_file(root, name):
    path = root / name
    if (not path.is_file() or path.is_symlink() or
            path.resolve(strict=True) != path.absolute()):
        raise ValueError("missing or redirected patch stage cache file: " + name)
    return path


class c_patch_lift_cache:
    """Cache raw isolated lifts; never cache selection-specific block partitions.

    Discovery can depend on other executable words and ELF data, so the
    full input image identity remains mandatory. Original table cases can
    be shared across patch selections without assuming CFG independence.
    """
    def __init__(self, root, scratch, stage_inputs):
        self.root = root
        self.scratch = scratch
        self.lowering = {key: stage_inputs[key] for key in ("ir_sources", "recompiler", "tooling")}
        self.pending = {}
        self.hits = 0
        self.misses = 0

    @staticmethod
    def validate(source, inputs, journal):
        if (not source.is_dir() or source.resolve(strict=True) != source.absolute() or
                source.name != json_digest(inputs)):
            raise ValueError("patch lift cache directory identity differs")
        manifest = json.loads(checked_stage_file(source, "manifest.json").read_text(encoding="utf-8"))
        if manifest.get("inputs") != inputs:
            raise ValueError("patch lift cache identity differs")
        record = manifest["record"]
        if set(record) != {"entry", "words", "blocks", "ir_sha256", "plan_sha256"}:
            raise ValueError("invalid patch lift cache record")
        entry = journal.validate({key: record[key] for key in ("entry", "words", "ir_sha256")})
        words, blocks = record["words"], record["blocks"]
        if (entry != inputs["entry"] or not isinstance(blocks, list) or
                any(type(pc) is not int for pc in blocks) or blocks != sorted(set(blocks)) or
                entry not in blocks or not set(blocks) <= {pc for pc, _ in words}):
            raise ValueError("patch lift cache block identity differs")
        ir = checked_stage_file(source, "module.ll")
        plan = checked_stage_file(source, "plan.txt")
        expected = ("EE_JIT_V1\n" + f"{entry} {len(words)} {len(blocks)}\nee_fn_{entry:08x}\n" +
                    "".join(f"{pc} {word}\n" for pc, word in words) +
                    "".join(f"{pc}\n" for pc in blocks)).encode("ascii")
        if (not 0 < ir.stat().st_size <= 16 * 1024 * 1024 or
                shared_ir.digest(ir) != record["ir_sha256"] or
                shared_ir.digest(plan) != record["plan_sha256"] or plan.read_bytes() != expected):
            raise ValueError("patch lift cache file hashes differ")
        return record

    def lift(self, folder, pc, recomp, elf, metadata_path, covered, journal, run, module_path):
        if covered or (metadata_path.parent / "ee_discovery_cache.bin").exists():
            raise ValueError("patch lift cache requires unrestricted isolated lifting")
        if elf.read_bytes() != journal.image:
            raise ValueError("patch lift input image differs")
        inputs = {"schema": "ee-patch-raw-lift-v1", "entry": pc,
                  "image_sha256": journal.identity["elf_sha256"], "lowering": self.lowering}
        key = json_digest(inputs)
        cache = self.root / key
        source = self.pending[key][0] if key in self.pending else cache
        if source.exists() or source.is_symlink():
            record = self.validate(source, inputs, journal)
            folder.mkdir()
            for name, digest in (("module.ll", "ir_sha256"), ("plan.txt", "plan_sha256")):
                target = folder / name
                shutil.copyfile(checked_stage_file(source, name), target)
                if shared_ir.digest(target) != record[digest]:
                    raise ValueError("patch lift cache changed during restore")
            record["plan"] = folder / "plan.txt"
            record["words"] = [tuple(pair) for pair in record["words"]]
            self.hits += 1
            return record
        record = stage_miss(folder, pc, recomp, elf, metadata_path, covered,
                            journal, run, module_path)
        self.misses += 1
        candidate = self.scratch / key
        candidate.mkdir(parents=True)
        for name in ("module.ll", "plan.txt"):
            shutil.copyfile(checked_stage_file(folder, name), candidate / name)
        raw = {name: value for name, value in record.items() if name != "plan"}
        (candidate / "manifest.json").write_text(
            json.dumps({"inputs": inputs, "record": raw}, indent=2), encoding="utf-8")
        self.validate(candidate, inputs, journal)
        self.pending[key] = (candidate, inputs, journal)
        return record

    def publish(self):
        # Called only after the full patch stage and source identities have
        # passed final authentication. Keep immutable private copies of the
        # raw lift even when the stage subsequently restricts its dispatch.
        if not self.pending:
            return
        self.root.mkdir(parents=True, exist_ok=True)
        if self.root.resolve(strict=True) != self.root.absolute():
            raise ValueError("redirected patch lift cache root")
        for key, (candidate, inputs, journal) in self.pending.items():
            destination = self.root / key
            if destination.exists() or destination.is_symlink():
                raise ValueError("patch lift cache publication collision")
            self.validate(candidate, inputs, journal)
            with tempfile.TemporaryDirectory(prefix=".pending-", dir=self.root) as temporary:
                private = Path(temporary) / key
                shutil.copytree(candidate, private)
                self.validate(private, inputs, journal)
                private.rename(destination)


def cache_stage_files(stage, records):
    if not isinstance(records, list) or not 1 <= len(records) <= 128:
        raise ValueError("invalid cached patch stage records")
    entries = [r["entry"] for r in records]
    if (any(type(pc) is not int or not 0 < pc <= 0xfffffffc or pc & 3 for pc in entries)
            or entries != sorted(set(entries))):
        raise ValueError("invalid cached patch stage entries")
    names = ["inventory.txt", "vsync.txt"]
    for record in records:
        prefixes = [f"owner-{record['entry']:08x}"]
        if "original_pair" in record:
            prefixes.append(f"original-{record['entry']:08x}")
        names.extend(f"{prefix}/{name}" for prefix in prefixes for name in ("plan.txt", "module.ll"))
    for name in names:
        checked_stage_file(stage, name)
    files = stage_identity(stage, records)
    if set(files) != set(names):
        raise ValueError("unexpected cached patch stage inputs")
    return files


def restore_stage_cache(cache, stage, inputs):
    if not cache.exists() and not cache.is_symlink():
        return None
    if not cache.is_dir() or cache.resolve(strict=True) != cache.absolute():
        raise ValueError("redirected patch stage cache")
    manifest = json.loads(checked_stage_file(cache, "manifest.json").read_text(encoding="utf-8"))
    if (manifest.get("schema") != STAGE_CACHE_SCHEMA or manifest.get("inputs") != inputs or
            manifest.get("key") != cache.name or cache.name != json_digest(inputs)):
        raise ValueError("patch stage cache identity differs")
    records = manifest["records"]
    files = cache_stage_files(cache, records)
    if files != manifest["files"]:
        raise ValueError("patch stage cache file hashes differ")
    stage.mkdir()
    for name in files:
        target = stage / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(checked_stage_file(cache, name), target)
    if cache_stage_files(stage, records) != files:
        raise ValueError("patch stage cache changed during restore")
    return records


def publish_stage_cache(cache, stage, inputs, records):
    files = cache_stage_files(stage, records)
    cache.parent.mkdir(parents=True, exist_ok=True)
    if cache.parent.resolve(strict=True) != cache.parent.absolute():
        raise ValueError("redirected patch stage cache root")
    if cache.exists() or cache.is_symlink():
        raise ValueError("patch stage cache publication collision")
    with tempfile.TemporaryDirectory(prefix=".pending-", dir=cache.parent) as temporary:
        candidate = Path(temporary) / "generation"
        candidate.mkdir()
        for name in files:
            target = candidate / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(checked_stage_file(stage, name), target)
        if cache_stage_files(candidate, records) != files:
            raise ValueError("patch stage cache changed during publication")
        manifest = {"schema": STAGE_CACHE_SCHEMA, "key": cache.name,
                    "inputs": inputs, "records": records, "files": files}
        (candidate / "manifest.json").write_text(json.dumps(manifest, indent=2),
                                                 encoding="utf-8", newline="\n")
        candidate.rename(cache)


def authenticate_native(elf, work, recomp, runner, bridge):
    """Validate the existing native receipt without publishing or relinking."""
    receipt = work / "translation-cache.json"
    marker = shared_ir.ir_directory(work) / "ee_functions.json"
    snapshot = shared_ir.read_json(receipt)
    emit_opt = snapshot.get("emit_opt")
    if type(emit_opt) is not int or emit_opt not in range(6):
        raise ValueError("invalid permanent AOT optimisation profile")
    import sys
    library = work / ("game-translated.dll" if os.name == "nt" else
                      "libgame-translated.dylib" if sys.platform == "darwin" else
                      "libgame-translated.so")
    for path in (receipt, marker, library, runner, *([bridge] if bridge is not None else [])):
        if not path.is_file() or path.is_symlink():
            raise ValueError("missing or redirected native patch input: " + str(path))
    inputs = run_game.translation_inputs(elf, recomp, run_game.SOURCE_DIR)
    validated = run_game.validate_cached_library_identity(
        receipt, inputs, emit_opt, marker, library)
    if snapshot != validated:
        raise ValueError("native translation receipt changed")
    return library, {"receipt_sha256": shared_ir.digest(receipt),
                     "library_sha256": validated["library_sha256"],
                     "metadata_sha256": validated["metadata_sha256"],
                     "runner_sha256": shared_ir.digest(runner),
                     "bridge_sha256": shared_ir.digest(bridge) if bridge is not None else None,
                     "emit_opt": emit_opt}


def patch_reserved_words(records):
    return ({pc for record in records for arm in (record, record.get("original_pair", {}))
             for pc, _ in arm.get("words", ())} |
            {pc for record in records for key in ("retired_blocks", "retired_padding")
             for pc in record.get(key, ())})


def ordinary_discovery_record(record, reserved):
    if any(pc in reserved for pc, _ in record["words"]) or set(record["blocks"]) & reserved:
        raise ValueError("ordinary JIT lift overlaps reserved patch instruction ownership")
    return record


def require_acknowledged_discoveries(pending, returncode):
    if pending:
        entries = ", ".join(f"request={sequence} pc=0x{record['entry']:08x}"
                            for sequence, record in sorted(pending.items()))
        raise ValueError(f"unacknowledged ordinary discovery admission: "
                         f"runner_exit={returncode} (0x{returncode & 0xffffffff:08x}); {entries}")


def discovery_input_hashes(required, optional=()):
    """Hash the files actually read during live admission, not dormant IR."""
    result = {}
    for path in (*required, *optional):
        if path.is_symlink():
            raise ValueError("redirected live discovery input: " + str(path))
        if path in optional and not path.exists():
            result[str(path)] = None
            continue
        if not path.is_file() or path.resolve(strict=True) != path.absolute():
            raise ValueError("missing or redirected live discovery input: " + str(path))
        result[str(path)] = shared_ir.digest(path)
    return result


def run_patch_discovery(command, env, directory, limit, recomp, elf, metadata_path,
                        metadata, records, journal, run, validate, *, validate_final=None, timeout_seconds=3600,
                        reserved_data=()):
    """Use the same zero-dispatch protocol, but never admit a patched owner.

    Keep this supervisor separate from run_game's translation receipt inputs.
    All journal entries come from the original ELF and acknowledged native
    admissions only. A later ordinary launch may promote them to AOT.
    """
    from ee_live_jit import collect_admissions
    if not 1 <= limit <= 128:
        raise ValueError("invalid ordinary discovery budget")
    directory.mkdir()
    reserved = patch_reserved_words(records) | set(reserved_data)
    existing = run_game.covered_pcs(metadata) | reserved
    pending, owned = {}, set()
    sequence, admitted, requested = 1, 0, 0
    command = [str(arg) for arg in command] + [f"--hot-expand-dir={directory}"]

    def poll():
        nonlocal admitted
        if any((record["plan"].parent / "accepted.txt").is_file()
               for record in pending.values()):
            validate()
            admitted += collect_admissions(pending, owned, journal, run_game.read_live_request)

    started = time.monotonic()
    # Inherit the supervisor's output stream. The launcher already tails
    # a regular log file; a private spool hid all native progress until exit.
    process = subprocess.Popen(command, env=env, stderr=subprocess.STDOUT)
    try:
        while process.poll() is None:
            poll()
            request = directory / f"request-{sequence}.txt"
            if request.is_file():
                compile_started = time.monotonic()
                try:
                    parts = run_game.read_live_request(request)
                    if len(parts) != 2 or int(parts[0]) != sequence:
                        raise ValueError("invalid ordinary discovery request")
                    pc = int(parts[1], 0)
                    # The next request may arrive between the outer poll and
                    # request-file lookup. Collect its preceding admission now.
                    poll()
                    if (not 0 < pc <= 0xfffffffc or pc & 3 or
                            pc in existing or pc in owned or
                            any(record["entry"] == pc for record in pending.values())):
                        raise ValueError("ordinary discovery request overlaps existing or pending ownership")
                    if requested >= limit:
                        raise ValueError("ordinary discovery budget reached")
                    journal.word(pc)
                    print(f"EE ordinary discovery preparing: request={sequence} pc=0x{pc:08x}",
                          flush=True)
                    phase = time.monotonic()
                    validate()
                    precheck_seconds = time.monotonic() - phase
                    phase = time.monotonic()
                    record = stage_miss(directory / f"jit-{sequence:04d}", pc, recomp,
                                        elf, metadata_path, existing | owned, journal,
                                        run, shared_ir.module_path)
                    ordinary_discovery_record(record, reserved)
                    lift_seconds = time.monotonic() - phase
                    phase = time.monotonic()
                    validate()
                    postcheck_seconds = time.monotonic() - phase
                    pending[sequence] = record
                    requested += 1
                    print(f"EE ordinary discovery prepared: request={sequence} pc=0x{pc:08x} "
                          f"words={len(record['words'])} blocks={len(record['blocks'])} "
                          f"ir_sha256={record['ir_sha256']} "
                          f"seconds={time.monotonic() - compile_started:.6f} "
                          f"precheck={precheck_seconds:.6f} lift={lift_seconds:.6f} "
                          f"postcheck={postcheck_seconds:.6f}", flush=True)
                    response = "jit=" + str(record["plan"].resolve())
                except Exception as error:
                    response = "ERROR: " + str(error).replace("\r", " ").replace("\n", " ")
                finally:
                    started += time.monotonic() - compile_started
                response_path = directory / f"response-{sequence}.txt"
                temporary = response_path.with_suffix(".tmp")
                temporary.write_text(f"{sequence}\n{response}\n", encoding="utf-8", newline="\n")
                temporary.replace(response_path)
                print(f"EE ordinary discovery response: request={sequence} "
                      f"result={'jit' if response.startswith('jit=') else response}", flush=True)
                sequence += 1
            if time.monotonic() - started > timeout_seconds:
                process.kill()
                raise ValueError("ordinary discovery runtime timeout")
            time.sleep(0.005)
        returncode = process.wait()
        print(f"EE ordinary discovery runner exit: {returncode} "
              f"(0x{returncode & 0xffffffff:08x})", flush=True)
        poll()
        require_acknowledged_discoveries(pending, returncode)
        if validate_final is not None:
            validate_final()
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
    print(f"EE patch JIT ordinary discovery: admitted={admitted} journal_entries={len(journal.entries)}",
          flush=True)
    return process.returncode


def combined_data_plan(data, patch, executable_groups, data_groups, metadata, records, *, partition_mixed=False):
    """Authenticate disjoint timing-1 RAM writes against both native inventories."""
    from common.ps2_patches import select_groups
    from audit_ps2_patch_spans import classify, data_plan_bytes, touched_words

    if partition_mixed:
        _, writes, _ = partition_mixed_selection(data, patch, executable_groups, data_groups)
    else:
        if not data_groups:
            return None
        # Validate the union, including group duplicates and byte overlap.
        select_groups(patch, executable_groups + data_groups)
        writes = select_groups(patch, data_groups)
    if not writes:
        return None
    plan = data_plan_bytes(classify(data, writes, metadata))
    staged_words = patch_reserved_words(records)
    if any(pc in staged_words for write in writes for pc in touched_words(write)):
        raise ValueError("RAM patch overlaps staged executable ownership")
    return plan


def certify_toggle_fields(fields, receipt, records):
    if not fields:
        return
    if (len(fields) > 64 or fields != sorted(set(fields)) or
            any(type(field) is not int or not 2 <= field <= 0xffffffff for field in fields)):
        raise ValueError("toggle fields must be strictly increasing integers >= 2")
    for row in receipt["writes"]:
        if row.get("timing") == 0:
            raise ValueError("boot patch requires restart")
        old, new = int(row["old_word"], 0), int(row["new_word"], 0)
        if old != new and (old >> 16 != new >> 16 or old >> 26 not in (9, 13, 15)):
            raise ValueError("toggle requires reversible immediate-only code changes")
    for record in records:
        pair = record.get("original_pair")
        if pair is None:
            if record["original_owner"] != record["entry"] or record["new_blocks"]:
                raise ValueError("toggle requires unchanged original dispatch ownership")
        elif (record["original_owner"] != 0 or record["entry"] not in record["new_blocks"] or
              record["blocks"] != pair["blocks"] or
              set(record["blocks"]) != set(record["new_blocks"]) or
              {pc for pc, _ in record["words"]} != {pc for pc, _ in pair["words"]}):
            raise ValueError("toggle requires matching original and projected paired ownership")


def live_group_plan(group_rows, ram_addresses, receipt, records):
    """Conservatively partition a combined certified inventory without new lifts.

    Shared normalized words, shared replacement owners and non-reversible
    owners lock the corresponding entire groups, not just individual words.
    A zero bit denotes a fixed group that is never disabled mid-session.
    """
    changed = {int(row["address"], 0): row for row in receipt["writes"]
               if int(row["old_word"], 0) != int(row["new_word"], 0)}
    owners = {}
    reasons = {}
    per_group = {}
    for name, rows in group_rows.items():
        addresses = {int(row["address"], 0) for row in rows}
        per_group[name] = addresses & changed.keys()
        for address in addresses:
            owners.setdefault(address, set()).add(name)
        if not per_group[name]:
            reasons[name] = "No reversible changed instruction"
        try:
            certify_toggle_fields([2], {"writes": rows}, [])
        except ValueError:
            reasons[name] = ("Boot patch requires restart" if any(row.get("timing") == 0 for row in rows)
                             else "Non-reversible executable change")
    for names in owners.values():
        if len(names) > 1:
            for name in names:
                reasons[name] = "Shared executable word"
    covered = set()
    for record in records:
        words = {pc for pc, _ in record["words"]} & changed.keys()
        covered.update(words)
        names = set().union(*(owners.get(pc, set()) for pc in words))
        if any(pc not in owners for pc in words):
            raise ValueError("live group partition misses a changed word")
        if len(names) > 1:
            for name in names:
                reasons[name] = "Shared compiled owner"
        try:
            certify_toggle_fields([2], {"writes": []}, [record])
        except ValueError:
            for name in names:
                reasons[name] = "Unpaired or changed dispatch ownership"
    if covered != changed.keys():
        raise ValueError("live group partition does not cover changed words")
    # An unchanged paired case has identical original and projected words.
    # It need not be assigned a group bit.
    code, ram, groups = {}, {}, []
    allowed = 0
    for name, addresses, kind in (
            [(name, addresses, "executable") for name, addresses in per_group.items()] +
            [(name, set(addresses), "ram") for name, addresses in ram_addresses.items()]):
        if not addresses:
            reasons.setdefault(name, "No eligible writes")
        if allowed.bit_count() >= 32:
            reasons.setdefault(name, "Live group limit reached")
        bit = 0
        if name not in reasons:
            bit = 1 << allowed.bit_count()
            allowed |= bit
            target = code if kind == "executable" else ram
            for address in addresses:
                if address in target:
                    raise ValueError("live group addresses overlap")
                target[address] = bit
        groups.append({"name": name, "kind": kind, "bit": bit,
                       "reason": reasons.get(name, "Live toggle" if kind == "executable" else
                                             "Live pause/resume writes")})
    plan = "EE_PATCH_GROUPS_V1\n" + str(allowed) + "\n"
    for mapping in (code, ram):
        plan += str(len(mapping)) + "\n"
        plan += "".join(f"{pc} {bit}\n" for pc, bit in sorted(mapping.items()))
    return plan.encode("ascii"), {"schema": "ee-patch-groups-v1", "allowed": allowed,
                                   "groups": groups}


def prepare_live_groups(data, patch, executable, ram, receipt, records):
    from common.ps2_patches import select_groups

    group_rows = {name: projection_report(data, patch, [name], normalize=True)[0]["writes"]
                  for name in executable}
    ram_addresses = {name: [write.address for write in select_groups(patch, [name])]
                     for name in ram}
    return live_group_plan(group_rows, ram_addresses, receipt, records)


def patch_jit_command(runner, elf, library, stage, disc, max_dispatches, window=False,
                      data_plan=None, toggle_fields=(), data_toggle_fields=(), overlay=None,
                      live_control_kind=None, live_control_dir=None):
    if not 1 <= max_dispatches <= 0xffffffff:
        raise ValueError("invalid dispatch limit")
    command = [str(runner), str(elf), str(library),
               f"--patch-vsync-plan={stage / 'vsync.txt'}",
               f"--patch-vsync-jit={stage}", f"--disc-folder={disc}",
               "--hle-startup", "--kseg-ram", "--ee-clock=reference-compat",
               "--sif-poll-limit=2048", "--loop-budget=1000000",
               "--loop-yield-resumes=16", "--memcard-discard-writes",
               "--speed-percent=0", f"--max-dispatches={max_dispatches}"]
    if data_plan is not None:
        command.append(f"--patch-data-vsync-plan={data_plan}")
    command.extend(f"--patch-jit-toggle-field={field}" for field in toggle_fields)
    command.extend(f"--patch-data-toggle-field={field}" for field in data_toggle_fields)
    if overlay is not None:
        command.append(f"--patch-aot-overlay={overlay}")
    if live_control_kind is not None:
        arm = {"executable": "code", "ram": "ram", "groups": "group"}[live_control_kind]
        command.append(f"--patch-live-{arm}-control={live_control_dir}")
    if window:
        command.append("--gs-webgpu-window")
    return command


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--group", action="append", default=[])
    parser.add_argument("--data-group", action="append", default=[],
                        help="Explicit disjoint timing-1 BSS/unmapped RAM group")
    parser.add_argument("--partition-mixed", action="store_true",
                        help="Internally separate mixed executable/BSS groups for restart-only Hybrid JIT")
    parser.add_argument("--allow-injected", action="store_true",
                        help="Opt-in bounded J trampolines and JAL tail wrappers")
    parser.add_argument("--allow-jump-tables", action="store_true",
                        help="Opt-in paired original/projected bounded JR case supplements")
    parser.add_argument("--cache-native", action="store_true",
                        help="Opt-in persistent relocatable ORC object cache; requires --cache-stage and --execute")
    parser.add_argument("--cache-stage", action="store_true",
                        help="Reuse a content-addressed private IR/plan generation")
    parser.add_argument("--build-overlay", action="store_true",
                        help="Build-only sparse native AOT libraries from certified staged IR")
    parser.add_argument("--use-overlay", action="store_true",
                        help="Execute authenticated sparse native AOT instead of ORC (isolated V1/paired V3)")
    parser.add_argument("--overlay-opt", type=int, choices=range(4), default=0)
    parser.add_argument("--audit-groups", action="store_true",
                        help="Read-only exact group names and AOT instruction ownership")
    parser.add_argument("--build-dir", type=Path, default=WORKSPACE_DIR / "build")
    parser.add_argument("--ee-recomp", type=Path)
    parser.add_argument("--runner", type=Path, help="Explicit native runner for execution")
    parser.add_argument("--catalogue-key", help="Expected GUI ELF SHA256:PNACH SHA256 selection")
    parser.add_argument("--execute", action="store_true", help="Explicit opt-in native patch JIT pilot")
    parser.add_argument("--bridge", type=Path, help="Native LLVM ORC bridge")
    parser.add_argument("--disc-folder", type=Path)
    parser.add_argument("--memcard", type=Path)
    parser.add_argument("--window", action="store_true")
    parser.add_argument("--idle-skip", action="store_true",
                        help="Opt-in idle skip for unaffected permanent AOT owners")
    parser.add_argument("--live-control-kind", choices=("executable", "ram", "groups"))
    parser.add_argument("--live-control-dir", type=Path)
    parser.add_argument("--toggle-field", type=int, action="append", default=[],
                        help="Experimental reversible immediate patch toggle at VBlank N >= 2")
    parser.add_argument("--data-toggle-field", type=int, action="append", default=[],
                        help="Stop/resume future RAM writes at VBlank N >= 2 (no RAM rollback)")
    parser.add_argument("--discover-misses", type=int, default=0,
                        help="Opt-in bounded ordinary original-ELF JIT discoveries (1..128)")
    parser.add_argument("--max-dispatches", type=int, default=0xffffffff)
    args = parser.parse_args()
    try:
        if args.partition_mixed and (args.audit_groups or args.build_overlay or args.use_overlay):
            raise ValueError("mixed selection partition is available only for JIT preparation")
        if bool(args.live_control_kind) != bool(args.live_control_dir):
            raise ValueError("live control requires kind and session directory")
        if args.live_control_kind:
            if (not args.execute or args.discover_misses or args.toggle_field or args.data_toggle_field or
                    (args.live_control_kind == "executable" and (args.allow_injected or args.data_group)) or
                    (args.live_control_kind == "ram" and (not args.data_group or args.use_overlay))):
                raise ValueError("incompatible live patch control configuration")
            folder = args.live_control_dir.absolute()
            if not folder.is_dir() or folder.resolve(strict=True) != folder or any(folder.iterdir()):
                raise ValueError("live control requires an empty, non-redirected session directory")
            args.live_control_dir = folder
        if args.build_overlay and (not args.cache_stage or args.execute or args.audit_groups or
                                   args.data_group):
            raise ValueError("--build-overlay requires --cache-stage and executable-only non-executing preflight")
        if args.use_overlay and (not args.execute or not args.cache_stage or args.build_overlay or
                                 args.cache_native or args.allow_injected or args.data_group or
                                 args.discover_misses or args.bridge is not None):
            raise ValueError("--use-overlay requires isolated executable-only --execute --cache-stage without ORC")
        if args.overlay_opt != 0 and not (args.build_overlay or args.use_overlay):
            raise ValueError("--overlay-opt requires --build-overlay or --use-overlay")
        if args.toggle_field and (not args.execute or args.data_group or args.discover_misses or
                                  args.allow_injected):
            raise ValueError("--toggle-field requires isolated executable-only same-CFG execution")
        certify_toggle_fields(args.toggle_field, {"writes": []}, [])
        if args.data_toggle_field and (not args.execute or not args.data_group or
                                       args.toggle_field or args.discover_misses):
            raise ValueError("--data-toggle-field requires RAM groups, fixed executable generation and no discovery")
        certify_toggle_fields(args.data_toggle_field, {"writes": []}, [])
        if not 0 <= args.discover_misses <= 128 or (args.discover_misses and not args.execute):
            raise ValueError("--discover-misses requires explicit execution and a budget of 1..128")
        if args.cache_native and not (args.cache_stage and args.execute):
            raise ValueError("--cache-native requires --cache-stage and --execute")
        if args.audit_groups and (args.execute or args.allow_injected or args.allow_jump_tables or
                                  args.cache_stage or args.data_group):
            raise ValueError("--audit-groups cannot execute or allow injected code")
        if not args.group and not args.audit_groups:
            raise ValueError("select at least one --group or use --audit-groups")
        if args.execute:
            if (args.bridge is None and not args.use_overlay) or args.disc_folder is None:
                raise ValueError("--execute requires --disc-folder and --bridge unless using sparse AOT")
            if not 1 <= args.max_dispatches <= 0xffffffff:
                raise ValueError("invalid dispatch limit")
        elif (args.runner or args.bridge or args.disc_folder or args.memcard or args.window or
              args.idle_skip or args.max_dispatches != 0xffffffff):
            raise ValueError("runtime options require explicit --execute")
        elf = args.elf.resolve(strict=True)
        recomp = (args.ee_recomp or run_game.native_executable(
            args.build_dir, "ee_recomp", "Release")).resolve(strict=True)
        game, original = game_identity(elf)
        work = canonical_ee(elf, claim=False)
        if not work.is_dir() or work.resolve(strict=True) != work:
            raise ValueError("existing original AOT cache required")
        with shared_ir.ir_lock(work):
            data = elf.read_bytes()
            patch_path = discover_pnach(args.patch_dir, original["crc"])
            if patch_path is None or identity(data) != original:
                raise ValueError("no matching original ELF/PNACH")
            raw_patch = patch_path.read_bytes()
            patch = parse_pnach(raw_patch)
            if args.catalogue_key is not None and args.catalogue_key != original["sha256"] + ":" + patch.sha256:
                raise ValueError("ELF/PNACH changed; refresh the GUI patch selection")
            if args.audit_groups:
                sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
                recomp_hash = shared_ir.digest(recomp)
                metadata, hashes, _ = production_inventory(elf, game, sources, recomp_hash, [])
                groups = audit_group_ownership(data, patch, metadata, args.group)
                after, after_hashes, _ = production_inventory(elf, game, sources, recomp_hash, [])
                if (metadata != after or hashes != after_hashes or
                        elf.read_bytes() != data or patch_path.read_bytes() != raw_patch or
                        discover_pnach(args.patch_dir, original["crc"]) != patch_path or
                        shared_ir.digest(recomp) != recomp_hash or
                        run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) != sources):
                    raise ValueError("patch audit inputs changed")
                print(json.dumps({"schema": "ee-patch-jit-ownership-audit-v1",
                                  "original_elf": original, "patch_sha256": patch.sha256,
                                  "aot_modules": len(hashes), "groups": groups,
                                  "runtime_executed": False, "runtime_launch_allowed": False},
                                 indent=2), flush=True)
                return 0
            code_patch = patch
            mixed_groups = []
            if args.partition_mixed:
                code_patch, _, mixed_groups = partition_mixed_selection(
                    data, patch, args.group, args.data_group)
                if mixed_groups and (args.live_control_kind or args.toggle_field or args.data_toggle_field):
                    raise ValueError("mixed patch groups require restart-only execution")
            receipt, projected = projection_report(data, code_patch,
                                                   args.group, normalize=True, project=True)
            sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
            recomp_hash = shared_ir.digest(recomp)
            addresses = [row["address"] for row in receipt["writes"]]
            metadata, hashes, _ = production_inventory(elf, game, sources, recomp_hash, addresses)
            inventory = owner_inventory(metadata)
            file_data = certified_file_data(receipt, inventory)
            structure = certified_structure(data, projected, receipt, inventory)
            if (file_data or structure) and (not args.allow_injected or args.use_overlay or args.build_overlay or
                                           args.live_control_kind or args.toggle_field or args.data_toggle_field):
                raise ValueError("file-backed data or structural selections require restart-only Hybrid JIT")
            # Refuse unsafe RAM groups before any expensive case lifting.
            initial_data_plan = combined_data_plan(data, patch, args.group, args.data_group,
                                                   metadata, [], partition_mixed=args.partition_mixed)
            native = None
            if args.execute:
                from resolve_ps2_boot import resolve_boot_elf
                from launch_ps2_gui_patch import baseline_environment
                disc = args.disc_folder.resolve(strict=True)
                if resolve_boot_elf(disc).resolve(strict=True) != elf:
                    raise ValueError("disc boot ELF differs from authenticated ELF")
                runner = (args.runner or run_game.native_executable(
                    args.build_dir, "ee_game_runner", "Release")).resolve(strict=True)
                if not runner.is_file():
                    raise ValueError("native runner must be an existing file")
                bridge = args.bridge.resolve(strict=True) if args.bridge is not None else None
                card = args.memcard.resolve(strict=True) if args.memcard else None
                if card is not None and (not card.is_file() or card.stat().st_size != 8650752):
                    raise ValueError("raw PS2 memory card required")
                library, native = authenticate_native(elf, work, recomp, runner, bridge)
                env = baseline_environment(card, dict(os.environ))
                if bridge is not None:
                    env["PS2_EE_JIT_LIBRARY"] = str(bridge)
                else:
                    env.pop("PS2_EE_JIT_LIBRARY", None)
                env["PS2_IDLE_SKIP"] = "1" if args.idle_skip else "0"
                env.pop("PS2_EE_ORC_OBJECT_CACHE", None)
            with tempfile.TemporaryDirectory(prefix="ee-patch-jit-preflight-") as temporary:
                def run(command):
                    subprocess.run([str(arg) for arg in command], check=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
                stage = Path(temporary) / "stage"
                started = time.monotonic()
                cache, cache_inputs, cache_hit = None, None, False
                records = None
                lift_cache = None
                if args.cache_stage:
                    cache_inputs = stage_cache_identity(
                        receipt, metadata, hashes, sources, recomp_hash,
                        allow_injected=args.allow_injected, allow_jump_tables=args.allow_jump_tables)
                    cache = RUNTIME_DIR / game / "patch-jit-stages" / json_digest(cache_inputs)
                    records = restore_stage_cache(cache, stage, cache_inputs)
                    cache_hit = records is not None
                    if not cache_hit:
                        lift_cache = c_patch_lift_cache(RUNTIME_DIR / game / "patch-jit-lifts",
                                                       Path(temporary) / "lift-cache-pending", cache_inputs)
                if records is None:
                    records = stage_replacements(stage, projected, receipt, metadata, recomp, run,
                                                 allow_injected=args.allow_injected, original=data,
                                                 allow_jump_tables=args.allow_jump_tables,
                                                 lift_cache=lift_cache)
                certify_boot_owners(receipt, records)
                if file_data & patch_reserved_words(records):
                    raise ValueError("file-backed data overlaps staged executable ownership")
                certify_toggle_fields([2] if args.live_control_kind == "executable" else
                                      args.toggle_field, receipt, records)
                data_plan = combined_data_plan(data, patch, args.group, args.data_group, metadata, records,
                                               partition_mixed=args.partition_mixed)
                if data_plan != initial_data_plan:
                    raise ValueError("RAM plan changed during preparation")
                data_path = None
                if data_plan is not None:
                    data_path = Path(temporary) / "data-vsync.txt"
                    data_path.write_bytes(data_plan)
                preparation_seconds = time.monotonic() - started
                files = stage_identity(stage, records)
                staging_bytes = sum((stage / name).stat().st_size for name in files)
                after, after_hashes, _ = production_inventory(
                    elf, game, sources, recomp_hash, addresses)
                if (metadata != after or hashes != after_hashes or
                        elf.read_bytes() != data or patch_path.read_bytes() != raw_patch or
                        discover_pnach(args.patch_dir, original["crc"]) != patch_path or
                        shared_ir.digest(recomp) != recomp_hash or
                        run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) != sources):
                    raise ValueError("patch or AOT inputs changed during preparation")
                if data_plan != combined_data_plan(data, patch, args.group, args.data_group, after, records,
                                                   partition_mixed=args.partition_mixed):
                    raise ValueError("RAM plan changed during authentication")
                if args.execute:
                    if (authenticate_native(elf, work, recomp, runner, bridge) != (library, native) or
                            resolve_boot_elf(disc).resolve(strict=True) != elf or
                            stage_identity(stage, records) != files):
                        raise ValueError("native patch launch inputs changed")
                if cache is not None:
                    if stage_cache_identity(receipt, after, after_hashes, sources, recomp_hash,
                                            allow_injected=args.allow_injected,
                                            allow_jump_tables=args.allow_jump_tables) != cache_inputs:
                        raise ValueError("patch stage cache inputs changed")
                    if not cache_hit:
                        lift_cache.publish()
                        publish_stage_cache(cache, stage, cache_inputs, records)
                overlay = None
                private_overlay = None
                if args.build_overlay or args.use_overlay:
                    from ee_patch_aot_overlay import build_sparse_overlay, copy_private_overlay

                    if args.use_overlay and any(
                            "original_pair" not in record and
                            (record["original_owner"] != record["entry"] or record["new_blocks"])
                            for record in records):
                        raise ValueError("sparse AOT execution refuses unpaired dispatch additions")

                    def validate_overlay():
                        current, current_hashes, _ = production_inventory(
                            elf, game, sources, recomp_hash, addresses)
                        if (current != metadata or current_hashes != hashes or
                                elf.read_bytes() != data or patch_path.read_bytes() != raw_patch or
                                discover_pnach(args.patch_dir, original["crc"]) != patch_path or
                                shared_ir.digest(recomp) != recomp_hash or
                                run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) != sources or
                                stage_identity(stage, records) != files or
                                stage_cache_identity(receipt, current, current_hashes, sources,
                                                     recomp_hash, allow_injected=args.allow_injected,
                                                     allow_jump_tables=args.allow_jump_tables) != cache_inputs):
                            raise ValueError("sparse overlay source inputs changed")

                    overlay = build_sparse_overlay(
                        stage, records, RUNTIME_DIR / game / "patch-aot-overlays",
                        cache_inputs, files, args.overlay_opt, validate_overlay)
                    if args.use_overlay:
                        private_overlay = Path(temporary) / "native-overlay"
                        copy_private_overlay(overlay, private_overlay)
                        if authenticate_native(elf, work, recomp, runner, bridge) != (library, native):
                            raise ValueError("original native library changed during sparse overlay preparation")
                native_cache = None
                if args.cache_native:
                    native_cache = (RUNTIME_DIR / game / "patch-jit-native" /
                                    native_object_cache_key(native))
                    native_cache.mkdir(parents=True, exist_ok=True)
                    if native_cache.resolve(strict=True) != native_cache:
                        raise ValueError("redirected native object cache")
                    env["PS2_EE_ORC_OBJECT_CACHE"] = str(native_cache)
                print(json.dumps({"schema": "ee-patch-jit-preflight-v1", "projection": receipt,
                                  "recompiler_sha256": recomp_hash, "ir_sources": sources,
                                  "aot_modules": len(hashes), "replacement_count": len(records),
                                  "untouched_modules": len(hashes) - len({r["original_owner"] for r in records
                                                                            if r["original_owner"] != 0}),
                                  "injected_entry_count": sum(r["original_owner"] == 0 and "original_pair" not in r for r in records),
                                  "paired_case_count": sum("original_pair" in r for r in records),
                                  "replacements": records, "staging_bytes": staging_bytes,
                                  "preparation_seconds": preparation_seconds,
                                  "stage_cache": {"enabled": args.cache_stage, "hit": cache_hit,
                                                  "path": str(cache) if cache else None},
                                  "owner_lift_cache": {"hits": lift_cache.hits, "misses": lift_cache.misses}
                                  if lift_cache is not None else None,
                                  "native_object_cache": str(native_cache) if native_cache else None,
                                  "sparse_aot_overlay": overlay,
                                  "data_groups": args.data_group,
                                  "mixed_groups": mixed_groups,
                                  "file_backed_data_words": [f"0x{pc:08X}" for pc in sorted(file_data)],
                                  "structural_rewrite": bool(structure),
                                  "data_plan_sha256": hashlib.sha256(data_plan).hexdigest() if data_plan else None,
                                  "ordinary_discovery_budget": args.discover_misses,
                                  "live_control_kind": args.live_control_kind,
                                  "toggle_fields": args.toggle_field,
                                  "data_toggle_fields": args.data_toggle_field,
                                  "idle_skip_requested": args.idle_skip,
                                  "native": native, "runtime_executed": False,
                                  "runtime_launch_allowed": args.execute}, indent=2), flush=True)
                if args.execute:
                    command = patch_jit_command(runner, elf, library, stage, disc,
                                                args.max_dispatches, args.window, data_path,
                                                args.toggle_field, args.data_toggle_field,
                                                overlay=private_overlay,
                                                live_control_kind=args.live_control_kind,
                                                live_control_dir=args.live_control_dir)
                    if data_path is not None and data_path.read_bytes() != data_plan:
                        raise ValueError("private RAM plan changed before launch")
                    if args.live_control_kind == "groups":
                        plan_bytes, group_status = prepare_live_groups(
                            data, patch, args.group, args.data_group, receipt, records)
                        if any(args.live_control_dir.iterdir()):
                            raise ValueError("live group session directory is no longer empty")
                        (args.live_control_dir / "group-plan.txt").write_bytes(plan_bytes)
                        (args.live_control_dir / "groups.json").write_text(
                            json.dumps(group_status), encoding="utf-8")
                    if args.discover_misses:
                        journal_path = RUNTIME_DIR / game / "jit-discovery.json"
                        if journal_path.resolve() != journal_path.absolute():
                            raise ValueError("redirected original discovery journal")
                        journal = DiscoveryJournal(journal_path, elf, sources)

                        # The canonical AOT lock remains held for the entire
                        # session. Its full IR inventory was authenticated
                        # before launch; dormant IR is not read by the runner
                        # or isolated lift. Check it again after execution.
                        marker = shared_ir.ir_directory(work) / "ee_functions.json"
                        translation_receipt = work / "translation-cache.json"
                        discovery_cache = marker.parent / "ee_discovery_cache.bin"
                        required = (elf, patch_path, recomp, marker, translation_receipt,
                                    library, runner, bridge)
                        optional = (discovery_cache,)
                        pinned = discovery_input_hashes(required, optional)
                        expected = {
                            elf: original["sha256"], patch_path: patch.sha256, recomp: recomp_hash,
                            marker: native["metadata_sha256"],
                            translation_receipt: native["receipt_sha256"],
                            library: native["library_sha256"], runner: native["runner_sha256"],
                            bridge: native["bridge_sha256"],
                        }
                        if any(pinned[str(path)] != digest for path, digest in expected.items()):
                            raise ValueError("live discovery input changed before launch")

                        def validate():
                            if (discovery_input_hashes(required, optional) != pinned or
                                    discover_pnach(args.patch_dir, original["crc"]) != patch_path or
                                    run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) != sources or
                                    stage_identity(stage, records) != files or
                                    (data_path is not None and data_path.read_bytes() != data_plan)):
                                raise ValueError("patch or original discovery inputs changed")

                        def validate_final():
                            validate()
                            current, current_hashes, _ = production_inventory(
                                elf, game, sources, recomp_hash, addresses)
                            if (current != metadata or current_hashes != hashes or
                                    authenticate_native(elf, work, recomp, runner, bridge) != (library, native)):
                                raise ValueError("patch or original discovery inventory changed")

                        code = run_patch_discovery(command, env, Path(temporary) / "discovery",
                                                   args.discover_misses, recomp, elf,
                                                   shared_ir.ir_directory(work) / "ee_functions.json",
                                                   metadata, records, journal, run, validate,
                                                   validate_final=validate_final,
                                                   reserved_data=file_data)
                    else:
                        code = subprocess.run(command, env=env, check=False).returncode
                    print(f"EE patch JIT process exit: {code}", flush=True)
                    return code
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Patch JIT preflight refused: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
