#!/usr/bin/env python3
"""Prepare a bounded, isolated executable-patch JIT replacement inventory.

No code is executed, no cache is published, and no guest memory is changed.
This first gate only supports timing-1 executable patches preserving every
affected owner's instruction and dispatch inventory.
"""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import run_game
import shared_ee_ir as shared_ir
from audit_ps2_patch_gameplay import production_inventory
from ee_jit_discovery import DiscoveryJournal
from ee_live_jit import stage_miss
from project_ps2_patches import identity, projection_report
from r5900_layout import RUNTIME_DIR, WORKSPACE_DIR, game_identity
from common.ps2_patches import discover_pnach, parse_pnach


def pcs(function, key):
    values = [int(value, 0) for value in function[key]]
    if len(values) != len(set(values)) or any(
            value <= 0 or value > 0xfffffffc or value & 3 for value in values):
        raise ValueError(f"invalid {key} inventory")
    return set(values)


def replacement_owners(metadata, receipt):
    writes = receipt["writes"]
    if not writes or any(row["timing"] != 1 or
                         row["status"] != "file_backed" or
                         row.get("executable") is not True for row in writes):
        raise ValueError("only file-backed timing-1 executable patches supported")
    changed = {int(row["address"], 0) for row in writes
               if int(row["old_word"], 0) != int(row["new_word"], 0)}
    if not changed:
        raise ValueError("no changed instruction words")
    functions = metadata["functions"]
    if len(functions) != metadata["function_count"]:
        raise ValueError("incomplete AOT metadata")
    owners = {}
    all_blocks = {}
    affected = set()
    covered = set()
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
        if words & changed:
            affected.add(entry)
            covered.update(words & changed)
    if covered != changed:
        missing = ", ".join(f"0x{pc:08x}" for pc in sorted(changed - covered))
        raise ValueError("patch includes unowned executable words: " + missing)
    if len(affected) > 128:
        raise ValueError("replacement owner budget exceeded")
    for entry in affected:
        function, words, blocks = owners[entry]
        if function["unsupported_count"] != 0:
            raise ValueError("affected owner contains unsupported instructions")
        if any(all_blocks[block] != {entry} for block in blocks):
            raise ValueError("shared dispatch ownership requires a later patch gate")
    return [owners[entry] for entry in sorted(affected)]


def stage_replacements(folder, projected, receipt, metadata, recomp, run):
    """Re-lift precisely the affected owners; do not reuse original discovery."""
    owners = replacement_owners(metadata, receipt)
    folder.mkdir()
    image = folder / "projected.elf"
    image.write_bytes(projected)
    if identity(projected) != receipt["projected_elf"]:
        raise ValueError("projected ELF identity differs")
    # Local word reader only; never persist these patched words in the
    # original discovery journal. The dummy metadata path has no cache.
    words = DiscoveryJournal(folder / "unused-journal.json", image, {})
    records = []
    for function, original_words, original_blocks in owners:
        entry = int(function["vaddr"], 0)
        record = stage_miss(folder / f"owner-{entry:08x}", entry, recomp,
                            image, folder / "unused-metadata.json", set(),
                            words, run, shared_ir.module_path)
        if ({pc for pc, _ in record["words"]} != original_words or
                set(record["blocks"]) != original_blocks):
            raise ValueError(f"patched owner 0x{entry:08x} changes instruction or dispatch ownership")
        records.append({"entry": entry, "words": record["words"],
                        "blocks": record["blocks"], "ir_sha256": record["ir_sha256"],
                        "plan_sha256": record["plan_sha256"]})
    # Private staging bundle for a separately gated native runner session.
    # These files are not a persistent cache and contain no runtime addresses.
    (folder / "inventory.txt").write_text(
        "EE_PATCH_JIT_V1\n" + str(len(records)) + "\n" +
        "".join(f"{record['entry']}\n" for record in records),
        encoding="ascii", newline="\n")
    masks = {int(span["address"], 0): int(span["byte_mask"], 0)
             for span in receipt["executable_spans"]}
    rows = receipt["writes"]
    (folder / "vsync.txt").write_text(
        "ps2-executable-vsync-v2\n" + str(len(rows)) + "\n" +
        "".join(f"{int(row['address'], 0):08x} {int(row['old_word'], 0):08x} "
                f"{int(row['new_word'], 0):08x} {masks[int(row['address'], 0)]:08x}\n"
                for row in rows), encoding="ascii", newline="\n")
    return records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--build-dir", type=Path, default=WORKSPACE_DIR / "build")
    parser.add_argument("--ee-recomp", type=Path)
    args = parser.parse_args()
    try:
        elf = args.elf.resolve(strict=True)
        recomp = (args.ee_recomp or run_game.native_executable(
            args.build_dir, "ee_recomp", "Release")).resolve(strict=True)
        game, original = game_identity(elf)
        data = elf.read_bytes()
        patch_path = discover_pnach(args.patch_dir, original["crc"])
        if patch_path is None or identity(data) != original:
            raise ValueError("no matching original ELF/PNACH")
        raw_patch = patch_path.read_bytes()
        receipt, projected = projection_report(data, parse_pnach(raw_patch),
                                               args.group, normalize=True, project=True)
        sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR)
        recomp_hash = shared_ir.digest(recomp)
        addresses = [row["address"] for row in receipt["writes"]]
        metadata, hashes, _ = production_inventory(elf, game, sources, recomp_hash, addresses)
        with tempfile.TemporaryDirectory(prefix="ee-patch-jit-preflight-") as temporary:
            def run(command):
                subprocess.run([str(arg) for arg in command], check=True,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
            records = stage_replacements(Path(temporary) / "stage", projected, receipt,
                                         metadata, recomp, run)
            after, after_hashes, _ = production_inventory(
                elf, game, sources, recomp_hash, addresses)
            if (metadata != after or hashes != after_hashes or
                    elf.read_bytes() != data or patch_path.read_bytes() != raw_patch or
                    shared_ir.digest(recomp) != recomp_hash or
                    run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR) != sources):
                raise ValueError("patch or AOT inputs changed during preparation")
        print(json.dumps({"schema": "ee-patch-jit-preflight-v1", "projection": receipt,
                          "recompiler_sha256": recomp_hash, "ir_sources": sources,
                          "aot_modules": len(hashes), "replacement_count": len(records),
                          "untouched_modules": len(hashes) - len(records),
                          "replacements": records, "runtime_executed": False,
                          "runtime_launch_allowed": False}, indent=2))
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Patch JIT preflight refused: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
