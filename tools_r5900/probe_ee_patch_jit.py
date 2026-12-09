#!/usr/bin/env python3
"""Read-only targeted CFG probe for missing original owners and injected patches.

The isolated lifts are evidence, not admission certificates. No native code is
executed, no permanent IR is generated, and no discovery journal is updated.
"""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile

from prepare_ee_patch_jit import owner_inventory
from audit_ps2_patch_gameplay import production_inventory
from common.elf_patch_projection import load_segments
from common.ps2_patches import discover_pnach, parse_pnach
from ee_jit_discovery import DiscoveryJournal
from ee_live_jit import stage_miss
from project_ps2_patches import identity, projection_report
from r5900_layout import RUNTIME_DIR, WORKSPACE_DIR, canonical_ee, game_identity
import run_game
import shared_ee_ir as shared_ir


def address(pc):
    return f"0x{pc:08X}"


def direct_target(pc, word):
    if word >> 26 in (2, 3):
        return ((pc + 4) & 0xf0000000) | ((word & 0x03ffffff) << 2)
    return None


def indirect_entry_evidence(data, segments, lower, upper, all_words):
    """Bounded candidate hints, not proof of an indirect control transfer.

    A raw pointer in an executable PT_LOAD can be data. Only distinguish
    its mapping/ownership here; a subsequent lift or runtime observation
    must establish whether the value is actually used as a code target.
    """
    result = {}

    def add(target, kind, source):
        if lower <= target <= upper and target % 4 == 0 and target not in all_words:
            row = result.setdefault(target, {"pointer_sources": [],
                                             "materialized_sources": []})
            if len(row[kind]) < 16:
                row[kind].append(source)

    for segment in segments:
        skip = (-segment.address) & 3
        length = (segment.filesz - skip) & ~3
        if length <= 0:
            continue
        base = segment.address + skip
        raw = memoryview(data)[segment.offset + skip:segment.offset + skip + length]
        prior = 0
        for index, (word,) in enumerate(struct.iter_unpack("<I", raw)):
            source = base + index * 4
            if lower <= word <= upper and source not in all_words:
                add(word, "pointer_sources", {"address": source,
                    "executable_segment": bool(segment.flags & 1)})
            # LUI followed by ADDIU/ORI using that register. Require both
            # instructions to belong to the same authenticated AOT owner.
            if (index and segment.flags & 1 and prior >> 26 == 15 and
                    word >> 26 in (9, 13) and ((prior >> 16) & 31) != 0 and
                    ((word >> 21) & 31) == ((prior >> 16) & 31) and
                    ((word >> 16) & 31) != 0 and
                    all_words.get(source - 4, set()) & all_words.get(source, set())):
                low = word & 0xffff
                high = (prior & 0xffff) << 16
                target = ((high + low - (0x10000 if low & 0x8000 else 0)) & 0xffffffff
                          if word >> 26 == 9 else high | low)
                add(target, "materialized_sources", {"lui": source - 4,
                    "consumer": source, "operation": "addiu" if word >> 26 == 9 else "ori",
                    "owners": sorted(all_words[source - 4] & all_words[source])})
            prior = word
    return result


def candidate_entries(data, segments, pc, all_words, max_candidates=8):
    """Find bounded candidate roots, without declaring any of them executable entries."""
    lower = pc
    while lower >= 4 and pc - lower < 0x1000 and lower - 4 not in all_words:
        lower -= 4
    matches = [s for s in segments if s.flags & 1 and
               s.address <= pc and pc + 4 <= s.address + s.filesz]
    if len(matches) != 1:
        raise ValueError("missing or ambiguous executable segment")
    lower = max(lower, (matches[0].address + 3) & ~3)
    edges = {}
    for segment in segments:
        if not segment.flags & 1:
            continue
        skip = (-segment.address) & 3
        length = (segment.filesz - skip) & ~3
        if length <= 0:
            continue
        base = segment.address + skip
        raw = memoryview(data)[segment.offset + skip:segment.offset + skip + length]
        for index, (word,) in enumerate(struct.iter_unpack("<I", raw)):
            if word >> 26 not in (2, 3):
                continue
            source = base + index * 4
            target = direct_target(source, word)
            if not lower <= target <= pc or target in all_words:
                continue
            # Only rank instructions already owned by the authenticated AOT
            # inventory. Raw executable-segment data is not entry evidence.
            if source not in all_words:
                continue
            entry = edges.setdefault(target, {"jal": [], "j": []})
            entry["jal" if word >> 26 == 3 else "j"].append(source)
    indirect = indirect_entry_evidence(data, segments, lower, pc, all_words)
    ranked = sorted(edges.keys() | indirect.keys(), key=lambda target: (
        not edges.get(target, {}).get("jal"),
        not edges.get(target, {}).get("j"),
        not indirect.get(target, {}).get("materialized_sources"),
        not any(not item["executable_segment"]
                for item in indirect.get(target, {}).get("pointer_sources", [])),
        -target))
    # The beginning of the unowned gap is a heuristic, never a verified entry.
    # Reserve one slot for it even when many direct references are present.
    selected = ranked[:max_candidates]
    if lower not in selected and lower < pc:
        selected = selected[:max_candidates - 1] + [lower]
    return [{"entry": target, "gap_start_heuristic": target == lower,
             "jal_sources": sorted(edges.get(target, {}).get("jal", [])),
             "j_sources": sorted(edges.get(target, {}).get("j", [])),
             **indirect.get(target, {"pointer_sources": [], "materialized_sources": []})}
            for target in selected]


def bounded_absolute_tables(data, segments, owner, inventory):
    """Recognize guarded absolute JR tables inside one existing AOT owner.

    This is a diagnostic certificate, not a runtime admission or a claim that
    a table is immutable. Reusing the predicate as the table-base register
    after the branch is valid, provided the index and delay-slot survive.
    """
    owners, all_blocks, all_words = inventory
    _, owned_words, owned_blocks = owners[owner]

    def read(pc, executable):
        if pc < 0 or pc > 0xfffffffc or pc & 3:
            return None
        matches = [seg for seg in segments if pc < seg.address + seg.memsz
                   and pc + 4 > seg.address]
        if len(matches) != 1:
            return None
        seg = matches[0]
        if (pc < seg.address or pc + 4 > seg.address + seg.filesz or
                (executable and not seg.flags & 1)):
            return None
        return struct.unpack_from("<I", data, seg.offset + pc - seg.address)[0]

    def signed_low(word):
        return (word & 0xffff) - (0x10000 if word & 0x8000 else 0)

    results = []
    for pc in sorted(owned_words):
        sequence = set(range(pc, pc + 40, 4))
        if not sequence <= owned_words or pc + 12 not in owned_blocks:
            continue
        if any(all_words[address] != {owner} for address in sequence):
            continue
        w = [read(address, True) for address in range(pc, pc + 40, 4)]
        if None in w:
            continue
        index, pred, count = (w[0] >> 21) & 31, (w[0] >> 16) & 31, w[0] & 0xffff
        base = (w[3] >> 16) & 31
        if (w[0] >> 26 != 11 or not 1 <= count <= 256 or
                not index or not pred or not base or index in (pred, base) or
                w[1] >> 16 != (4 << 10 | pred << 5) or w[3] >> 21 != 15 << 5 or
                w[4] != (index << 16 | index << 11 | 2 << 6) or
                w[5] >> 16 != (9 << 10 | base << 5 | base) or
                w[6] not in (base << 21 | index << 16 | index << 11 | 0x21,
                             index << 21 | base << 16 | index << 11 | 0x21) or
                w[7] != (35 << 26 | index << 21 | index << 16) or
                w[8] != (index << 21 | 8) or w[9]):
            continue
        if w[2]:
            rd, op = (w[2] >> 11) & 31, w[2] & 63
            if (w[2] >> 26 or w[2] & 0x7c0 or op not in (0x21, 0x25, 0x2d) or
                    not rd or rd in (index, pred, base) or
                    ((w[2] >> 21) & 31 and (w[2] >> 16) & 31)):
                continue
        fallback = pc + 8 + 4 * signed_low(w[1])
        table = ((w[3] & 0xffff) << 16) + signed_low(w[5])
        if fallback not in owned_blocks or read(fallback, True) is None:
            continue
        if table < 0 or table + 4 * count > 0x100000000 or table & 3:
            continue
        slots = list(range(table, table + 4 * count, 4))
        targets = [read(slot, False) for slot in slots]
        if (any(slot in all_words for slot in slots) or
                any(target is None or read(target, True) is None for target in targets)):
            continue
        results.append({"owner": owner, "guard": pc, "dispatch": pc + 32,
                        "fallback": fallback, "table": table, "count": count,
                        "predicate_reused_as_base": pred == base,
                        "sequence": [(pc + 4 * i, word) for i, word in enumerate(w)],
                        "slots": list(zip(slots, targets)),
                        "unowned_targets": sorted(set(targets) - all_blocks.keys())})
    return results


def describe_lift(record, entry, changed, inventory):
    owners, all_blocks, all_words = inventory
    words = {pc for pc, _ in record["words"]}
    blocks = set(record["blocks"])
    word_owners = set().union(*(all_words.get(pc, set()) for pc in words))
    block_owners = set().union(*(all_blocks.get(pc, set()) for pc in blocks))
    result = {"entry": address(entry), "word_count": len(words),
              "block_count": len(blocks),
              "covered_changed_words": [address(pc) for pc in sorted(words & changed)],
              "aot_instruction_owners": [address(pc) for pc in sorted(word_owners)],
              "aot_dispatch_owners": [address(pc) for pc in sorted(block_owners)],
              "unowned_instruction_count": sum(pc not in all_words for pc in words),
              "unowned_dispatch_entries": [address(pc) for pc in sorted(blocks)
                                           if pc not in all_blocks],
              "ir_sha256": record["ir_sha256"]}
    if entry in owners:
        _, old_words, old_blocks = owners[entry]
        result.update(added_words=[address(pc) for pc in sorted(words - old_words)],
                      lost_words=[address(pc) for pc in sorted(old_words - words)],
                      added_blocks=[address(pc) for pc in sorted(blocks - old_blocks)],
                      lost_blocks=[address(pc) for pc in sorted(old_blocks - blocks)])
    return result


def probe(folder, elf, data, projected, receipt, metadata, recomp):
    inventory = owner_inventory(metadata)
    _, all_blocks, all_words = inventory
    changed = {int(row["address"], 0) for row in receipt["writes"]
               if row["old_word"] != row["new_word"]}
    rows = {int(row["address"], 0): row for row in receipt["writes"]}
    if (not changed or any(row["timing"] != 1 or row["status"] != "file_backed" or
                           row.get("executable") is not True for row in rows.values())):
        raise ValueError("probe requires timing-1 executable writes")
    projected_elf = folder / "projected.elf"
    projected_elf.write_bytes(projected)
    if identity(projected) != receipt["projected_elf"]:
        raise ValueError("projected ELF identity differs")
    original_reader = DiscoveryJournal(folder / "unused-original.json", elf, {})
    projected_reader = DiscoveryJournal(folder / "unused-projected.json", projected_elf, {})
    if original_reader.image != data:
        raise ValueError("original ELF changed")
    segments, _ = load_segments(data)
    affected = set().union(*(all_words.get(pc, set()) for pc in changed))
    if len(affected) > 128:
        raise ValueError("affected owner budget exceeded")
    redirects = []
    injected = set()
    missing = sorted(pc for pc in changed if pc not in all_words)
    missing_original = [pc for pc in missing if int(rows[pc]["old_word"], 0) != 0]
    if len(missing_original) > 16:
        raise ValueError("missing original word probe budget exceeded")
    for pc in sorted(changed):
        row = rows[pc]
        target = direct_target(pc, int(row["new_word"], 0))
        if target is None:
            continue
        old_target = direct_target(pc, int(row["old_word"], 0))
        if target == old_target:
            continue
        redirects.append({"source": address(pc), "target": address(target),
                          "old_target": address(old_target) if old_target is not None else None,
                          "source_aot_owners": [address(x) for x in sorted(all_words.get(pc, ()))],
                          "target_aot_dispatch_owners": [address(x) for x in sorted(all_blocks.get(target, ()))]})
        if target in rows and target not in all_words and target in changed:
            injected.add(target)

    def run(command):
        result = subprocess.run([str(arg) for arg in command], stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=120, check=False)
        if result.returncode:
            raise ValueError("isolated lift failed: " + result.stdout.decode("utf-8", "replace")[-2000:])

    cache = {}
    raw_records = {}

    def lift(entry, arm):
        key = (entry, arm)
        if key not in cache:
            image, reader = ((elf, original_reader) if arm == "original" else
                             (projected_elf, projected_reader))
            try:
                record = stage_miss(folder / f"{arm}-{entry:08x}", entry, recomp,
                                    image, folder / "unused-metadata.json", set(),
                                    reader, run, shared_ir.module_path)
                raw_records[key] = record
                cache[key] = describe_lift(record, entry, changed, inventory)
            except (OSError, ValueError, KeyError, TypeError, RuntimeError,
                    subprocess.SubprocessError) as error:
                cache[key] = {"entry": address(entry), "error": str(error)}
        return cache[key]

    replacements = [{"entry": address(entry), "original": lift(entry, "original"),
                     "projected": lift(entry, "projected")} for entry in sorted(affected)]
    injected_lifts = [lift(entry, "projected") for entry in sorted(injected)]
    missing_lifts = []
    for pc in missing_original:
        candidates = candidate_entries(data, segments, pc, all_words)
        evidence = []
        for candidate in candidates:
            entry = candidate["entry"]
            original = lift(entry, "original")
            row = {"entry": address(entry), "gap_start_heuristic": candidate["gap_start_heuristic"],
                   "jal_sources": [address(x) for x in candidate["jal_sources"]],
                   "j_sources": [address(x) for x in candidate["j_sources"]],
                   "pointer_sources": [dict(item, address=address(item["address"]))
                                       for item in candidate["pointer_sources"]],
                   "materialized_sources": [dict(item, lui=address(item["lui"]),
                       consumer=address(item["consumer"]),
                       owners=[address(x) for x in item["owners"]])
                       for item in candidate["materialized_sources"]],
                   "original": original}
            if address(pc) in original.get("covered_changed_words", []):
                row["projected"] = lift(entry, "projected")
                # An apparent new entry may instead be a missing part of an
                # existing owner. Re-lift bounded overlapping owners from
                # their actual original roots before considering admission.
                overlapping = sorted(set(original["aot_instruction_owners"]) |
                                     set(original["aot_dispatch_owners"]))
                if len(overlapping) > 8:
                    row["overlapping_owner_probe_refused"] = "owner probe budget exceeded"
                else:
                    row["overlapping_owner_lifts"] = [
                        {"entry": owner, "original": lift(int(owner, 0), "original"),
                         "projected": lift(int(owner, 0), "projected")}
                        for owner in overlapping]
            evidence.append(row)
        boundary = next((item["entry"] for item in candidates if item["gap_start_heuristic"]), pc)
        context = []
        for nearby in range(max(4, boundary - 32), min(0x100000000, boundary + 36), 4):
            try:
                word = original_reader.word(nearby)
            except ValueError:
                continue
            context.append({"address": address(nearby), "word": address(word),
                            "instruction_owners": [address(x) for x in sorted(all_words.get(nearby, ()))],
                            "dispatch_owners": [address(x) for x in sorted(all_blocks.get(nearby, ()))]})
        missing_lifts.append({"address": address(pc), "candidates": evidence,
                              "gap_boundary_words": context})
    # Prove the bounded table shape for owners already linked to successful
    # missing-word candidate lifts. Never guess a count from adjacent pointers.
    table_owners = {int(owner, 0) for item in missing_lifts
                    for candidate in item["candidates"]
                    for owner in candidate["original"].get("aot_instruction_owners", [])
                    if candidate["original"].get("covered_changed_words")}
    tables = []
    for owner in sorted(table_owners):
        for certificate in bounded_absolute_tables(data, segments, owner, inventory):
            targets = {target for _, target in certificate["slots"]}
            if not targets & {int(candidate["entry"], 0) for item in missing_lifts
                              for candidate in item["candidates"]}:
                continue
            original_certificates = bounded_absolute_tables(projected, segments, owner, inventory)
            same_table = certificate in original_certificates
            table_report = {"owner": address(owner), "guard": address(certificate["guard"]),
                            "dispatch": address(certificate["dispatch"]),
                            "fallback": address(certificate["fallback"]),
                            "table": address(certificate["table"]),
                            "count": certificate["count"],
                            "predicate_reused_as_base": certificate["predicate_reused_as_base"],
                            "unchanged_table_and_dispatch": same_table,
                            "sequence": [[address(pc), address(word)] for pc, word in certificate["sequence"]],
                            "slots": [[address(slot), address(target)] for slot, target in certificate["slots"]],
                            "unowned_targets": [address(pc) for pc in certificate["unowned_targets"]]}
            if not same_table or len(targets) > 32:
                table_report["partition_refused"] = "changed table/dispatch or target budget exceeded"
                tables.append(table_report)
                continue
            roots = set(certificate["unowned_targets"])
            case_rows, claimed, pending = [], set(), []
            for target in sorted(roots):
                original_lift = lift(target, "original")
                patched_lift = lift(target, "projected")
                row = {"entry": address(target), "original": original_lift,
                       "projected": patched_lift}
                case_rows.append(row)
                a = raw_records.get((target, "original"))
                b = raw_records.get((target, "projected"))
                if a is None or b is None:
                    continue
                old = dict(a["words"])
                new = dict(b["words"])
                same = set(old) == set(new) and a["blocks"] == b["blocks"]
                delta = {pc for pc in old.keys() & new.keys() if old[pc] != new[pc]}
                row["same_cfg"] = same
                row["changed_words"] = [address(pc) for pc in sorted(delta)]
                row["unrelated_aot_block_overlap"] = [address(pc) for pc in b["blocks"]
                    if pc in all_blocks and all_blocks[pc] != {owner}]
                if (same and delta <= changed and not delta & all_words.keys() and
                        not row["unrelated_aot_block_overlap"]):
                    pending.append((target, set(b["blocks"]) - all_blocks.keys(), row))
            # Reserve every table root before assigning shared resume cases.
            # No existing AOT entry or another table root is shadowed.
            for target, blocks, row in pending:
                publish = (blocks - roots - claimed) | {target}
                row["proposed_dispatch_blocks"] = [address(pc) for pc in sorted(publish)]
                claimed.update(publish)
            table_report["cases"] = case_rows
            table_report["partition_complete"] = len(pending) == len(roots)
            table_report["covered_missing_words"] = sorted({pc for row in case_rows
                if "proposed_dispatch_blocks" in row for pc in row["changed_words"]})
            table_report["proposed_new_dispatch_count"] = len(claimed)
            tables.append(table_report)
    return {"redirects": redirects, "missing_original_words": missing_lifts,
            "bounded_jump_tables": tables,
            "unowned_zero_to_nonzero_words": [address(pc) for pc in missing
                                              if int(rows[pc]["old_word"], 0) == 0],
            "replacement_lifts": replacements, "injected_target_lifts": injected_lifts}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--build-dir", type=Path, default=WORKSPACE_DIR / "build")
    args = parser.parse_args()
    try:
        elf = args.elf.resolve(strict=True)
        recomp = run_game.native_executable(args.build_dir, "ee_recomp", "Release").resolve(strict=True)
        game, original = game_identity(elf)
        work = canonical_ee(elf, claim=False)
        if not work.is_dir() or work.resolve(strict=True) != work:
            raise ValueError("existing original AOT cache required")
        with shared_ir.ir_lock(work):
            data = elf.read_bytes()
            path = discover_pnach(args.patch_dir, original["crc"])
            if path is None or identity(data) != original:
                raise ValueError("no matching original ELF/PNACH")
            raw = path.read_bytes()
            receipt, projected = projection_report(data, parse_pnach(raw), args.group,
                                                   normalize=True, project=True)
            sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
            recomp_hash = shared_ir.digest(recomp)
            metadata, hashes, _ = production_inventory(elf, game, sources, recomp_hash, [])
            with tempfile.TemporaryDirectory(prefix="ee-patch-cfg-probe-") as temporary:
                result = probe(Path(temporary), elf, data, projected, receipt, metadata, recomp)
            after, after_hashes, _ = production_inventory(elf, game, sources, recomp_hash, [])
            if (metadata != after or hashes != after_hashes or elf.read_bytes() != data or
                    path.read_bytes() != raw or discover_pnach(args.patch_dir, original["crc"]) != path or
                    shared_ir.digest(recomp) != recomp_hash or
                    run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) != sources):
                raise ValueError("patch CFG probe inputs changed")
            print(json.dumps({"schema": "ee-patch-jit-cfg-probe-v1", "projection": receipt,
                              "aot_modules": len(hashes), **result,
                              "runtime_executed": False, "runtime_launch_allowed": False},
                             indent=2), flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Patch CFG probe refused: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
