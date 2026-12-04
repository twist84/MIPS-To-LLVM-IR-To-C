#!/usr/bin/env python3
"""Prepare a bounded, isolated executable-patch JIT replacement inventory.

Preflight is non-executing by default. Explicit --execute uses a verified
original AOT library and a temporary replacement generation. Only timing-1
executable patches preserving instruction and dispatch ownership are supported.
"""
import argparse
import json
import os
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


def replacement_owners(metadata, receipt, *, inventory=None):
    writes = receipt["writes"]
    if not writes or any(row["timing"] != 1 or
                         row["status"] != "file_backed" or
                         row.get("executable") is not True for row in writes):
        raise ValueError("only file-backed timing-1 executable patches supported")
    changed = {int(row["address"], 0) for row in writes
               if int(row["old_word"], 0) != int(row["new_word"], 0)}
    if not changed:
        raise ValueError("no changed instruction words")
    owners, all_blocks, all_words = (owner_inventory(metadata) if inventory is None else inventory)
    missing = changed - all_words.keys()
    if missing:
        raise ValueError("patch includes unowned executable words: " +
                         ", ".join(f"0x{pc:08x}" for pc in sorted(missing)))
    affected = set().union(*(all_words[pc] for pc in changed))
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
        if kind != "executable":
            row["reason"] = "not a timing-1 executable-only selection"
            continue
        try:
            receipt, _ = projection_report(data, patch, [group.name],
                                           normalize=True, project=False)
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
            selected = replacement_owners(metadata, receipt, inventory=inventory)
            row["replacement_owners"] = [fn["vaddr"] for fn, _, _ in selected]
            row["ownership_eligible"] = True
        except (ValueError, KeyError) as error:
            row["reason"] = str(error)
    return groups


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


def stage_identity(folder, records):
    """Bind the exact private runner inputs to the authenticated lift."""
    files = {"inventory.txt": shared_ir.digest(folder / "inventory.txt"),
             "vsync.txt": shared_ir.digest(folder / "vsync.txt")}
    for record in records:
        owner = f"owner-{record['entry']:08x}"
        for name, key in (("plan.txt", "plan_sha256"), ("module.ll", "ir_sha256")):
            relative = f"{owner}/{name}"
            digest = shared_ir.digest(folder / relative)
            if digest != record[key]:
                raise ValueError("staged patch owner changed: " + relative)
            files[relative] = digest
    return files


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
    for path in (receipt, marker, library, runner, bridge):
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
                     "bridge_sha256": shared_ir.digest(bridge),
                     "emit_opt": emit_opt}


def patch_jit_command(runner, elf, library, stage, disc, max_dispatches, window=False):
    if not 1 <= max_dispatches <= 0xffffffff:
        raise ValueError("invalid dispatch limit")
    command = [str(runner), str(elf), str(library),
               f"--patch-vsync-plan={stage / 'vsync.txt'}",
               f"--patch-vsync-jit={stage}", f"--disc-folder={disc}",
               "--hle-startup", "--kseg-ram", "--ee-clock=reference-compat",
               "--sif-poll-limit=2048", "--loop-budget=1000000",
               "--loop-yield-resumes=16", "--memcard-discard-writes",
               "--speed-percent=0", f"--max-dispatches={max_dispatches}"]
    if window:
        command.append("--gs-webgpu-window")
    return command


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--group", action="append", default=[])
    parser.add_argument("--audit-groups", action="store_true",
                        help="Read-only exact group names and AOT instruction ownership")
    parser.add_argument("--build-dir", type=Path, default=WORKSPACE_DIR / "build")
    parser.add_argument("--ee-recomp", type=Path)
    parser.add_argument("--execute", action="store_true", help="Explicit opt-in native patch JIT pilot")
    parser.add_argument("--bridge", type=Path, help="Native LLVM ORC bridge")
    parser.add_argument("--disc-folder", type=Path)
    parser.add_argument("--memcard", type=Path)
    parser.add_argument("--window", action="store_true")
    parser.add_argument("--max-dispatches", type=int, default=0xffffffff)
    args = parser.parse_args()
    try:
        if args.audit_groups and args.execute:
            raise ValueError("--audit-groups cannot execute")
        if not args.group and not args.audit_groups:
            raise ValueError("select at least one --group or use --audit-groups")
        if args.execute:
            if args.bridge is None or args.disc_folder is None:
                raise ValueError("--execute requires --bridge and --disc-folder")
            if not 1 <= args.max_dispatches <= 0xffffffff:
                raise ValueError("invalid dispatch limit")
        elif args.bridge or args.disc_folder or args.memcard or args.window or args.max_dispatches != 0xffffffff:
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
            if args.audit_groups:
                sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR)
                recomp_hash = shared_ir.digest(recomp)
                metadata, hashes, _ = production_inventory(elf, game, sources, recomp_hash, [])
                groups = audit_group_ownership(data, patch, metadata, args.group)
                after, after_hashes, _ = production_inventory(elf, game, sources, recomp_hash, [])
                if (metadata != after or hashes != after_hashes or
                        elf.read_bytes() != data or patch_path.read_bytes() != raw_patch or
                        discover_pnach(args.patch_dir, original["crc"]) != patch_path or
                        shared_ir.digest(recomp) != recomp_hash or
                        run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR) != sources):
                    raise ValueError("patch audit inputs changed")
                print(json.dumps({"schema": "ee-patch-jit-ownership-audit-v1",
                                  "original_elf": original, "patch_sha256": patch.sha256,
                                  "aot_modules": len(hashes), "groups": groups,
                                  "runtime_executed": False, "runtime_launch_allowed": False},
                                 indent=2), flush=True)
                return 0
            receipt, projected = projection_report(data, patch,
                                                   args.group, normalize=True, project=True)
            sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR)
            recomp_hash = shared_ir.digest(recomp)
            addresses = [row["address"] for row in receipt["writes"]]
            metadata, hashes, _ = production_inventory(elf, game, sources, recomp_hash, addresses)
            native = None
            if args.execute:
                from resolve_ps2_boot import resolve_boot_elf
                from launch_ps2_gui_patch import baseline_environment
                disc = args.disc_folder.resolve(strict=True)
                if resolve_boot_elf(disc).resolve(strict=True) != elf:
                    raise ValueError("disc boot ELF differs from authenticated ELF")
                runner = run_game.native_executable(
                    args.build_dir, "ee_game_runner", "Release").resolve(strict=True)
                bridge = args.bridge.resolve(strict=True)
                card = args.memcard.resolve(strict=True) if args.memcard else None
                if card is not None and (not card.is_file() or card.stat().st_size != 8650752):
                    raise ValueError("raw PS2 memory card required")
                library, native = authenticate_native(elf, work, recomp, runner, bridge)
                env = baseline_environment(card, dict(os.environ))
                env["PS2_EE_JIT_LIBRARY"] = str(bridge)
            with tempfile.TemporaryDirectory(prefix="ee-patch-jit-preflight-") as temporary:
                def run(command):
                    subprocess.run([str(arg) for arg in command], check=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
                stage = Path(temporary) / "stage"
                started = time.monotonic()
                records = stage_replacements(stage, projected, receipt, metadata, recomp, run)
                preparation_seconds = time.monotonic() - started
                files = stage_identity(stage, records)
                staging_bytes = sum((stage / name).stat().st_size for name in files)
                after, after_hashes, _ = production_inventory(
                    elf, game, sources, recomp_hash, addresses)
                if (metadata != after or hashes != after_hashes or
                        elf.read_bytes() != data or patch_path.read_bytes() != raw_patch or
                        discover_pnach(args.patch_dir, original["crc"]) != patch_path or
                        shared_ir.digest(recomp) != recomp_hash or
                        run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR) != sources):
                    raise ValueError("patch or AOT inputs changed during preparation")
                if args.execute:
                    if (authenticate_native(elf, work, recomp, runner, bridge) != (library, native) or
                            resolve_boot_elf(disc).resolve(strict=True) != elf or
                            stage_identity(stage, records) != files):
                        raise ValueError("native patch launch inputs changed")
                print(json.dumps({"schema": "ee-patch-jit-preflight-v1", "projection": receipt,
                                  "recompiler_sha256": recomp_hash, "ir_sources": sources,
                                  "aot_modules": len(hashes), "replacement_count": len(records),
                                  "untouched_modules": len(hashes) - len(records),
                                  "replacements": records, "staging_bytes": staging_bytes,
                                  "preparation_seconds": preparation_seconds,
                                  "native": native, "runtime_executed": False,
                                  "runtime_launch_allowed": args.execute}, indent=2), flush=True)
                if args.execute:
                    command = patch_jit_command(runner, elf, library, stage, disc,
                                                args.max_dispatches, args.window)
                    result = subprocess.run(command, env=env, check=False)
                    return result.returncode
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Patch JIT preflight refused: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
