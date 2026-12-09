#!/usr/bin/env python3
"""Read-only comparison of authenticated production and cold patched IR."""
import argparse
import json
from pathlib import Path

from audit_ps2_patch_ir import scan_modules
from compare_ps2_patch_ir import authenticate_projection, comparison_key, inventory_delta
from r5900_layout import GENERATED_DIR, RUNTIME_DIR, WORKSPACE_DIR
import run_game
import shared_ee_ir as shared_ir


def coverage_delta(production, candidate):
    wanted = [int(f["vaddr"], 0) for f in production["functions"]]
    entries = {int(f["vaddr"], 0) for f in candidate["functions"]}
    blocks = run_game.covered_pcs(candidate)
    return {
        "missing_module_entries": [f"0x{pc:08X}" for pc in wanted if pc not in entries],
        "missing_dispatch_entries": [f"0x{pc:08X}" for pc in wanted if pc not in blocks],
        "missing_production_block_pcs": [
            f"0x{pc:08X}" for pc in sorted(run_game.covered_pcs(production) - blocks)],
    }


def production_inventory(elf, game, sources, recomp_hash, addresses):
    work = GENERATED_DIR / game / "ee"
    if work.resolve(strict=True) != work:
        raise ValueError("redirected production directory")
    receipt = work / "translation-cache.json"
    snapshot = shared_ir.read_json(receipt)
    ir = shared_ir.ir_directory(work)
    marker = ir / "ee_functions.json"
    meta = shared_ir.read_json(marker)
    if (snapshot.get("schema") != run_game.CACHE_SCHEMA or
            snapshot.get("inputs", {}).get("ELF") != sources["ELF"] or
            snapshot.get("inputs", {}).get("ee_recomp") != recomp_hash or
            not shared_ir.matching_sources(snapshot.get("ir_sources"), sources) or
            snapshot.get("metadata_sha256") != shared_ir.digest(marker) or
            shared_ir.elf_path(meta, ir) != elf):
        raise ValueError("production gameplay inventory provenance mismatch")
    hashes, comments = scan_modules(ir, meta, addresses)
    if hashes != snapshot.get("ir_hashes") or len(hashes) != meta["function_count"]:
        raise ValueError("production IR differs from translation receipt")
    if shared_ir.active(marker):
        shared_ir.current_state(marker, sources, hashes)
    return meta, hashes, comments


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--projection", required=True, type=Path)
    parser.add_argument("--comparison", required=True, type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--ee-recomp", type=Path)
    parser.add_argument("--build-dir", type=Path, default=WORKSPACE_DIR / "build")
    parser.add_argument("--config", default="Release")
    args = parser.parse_args()
    try:
        elf = args.elf.resolve(strict=True)
        recomp = args.ee_recomp
        if recomp is None and (run_game.SOURCE_DIR / "include/ee/ee_fmac_policy.h").exists():
            recomp = run_game.native_executable(args.build_dir, "ee_recomp", args.config)
        directory = args.comparison.resolve(strict=True)
        game, projection = authenticate_projection(elf, args.patch_dir, args.projection)
        receipt = shared_ir.read_json(directory / "comparison.json")
        sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
        recomp_hash = receipt["input_hashes"]["recompiler"]
        key = comparison_key(projection, recomp_hash, sources)
        if (directory != (GENERATED_DIR / "patches" / game / key[:24]).resolve() or
                receipt["comparison_key"] != key or receipt["projection"] != projection or
                receipt["complete"] is not True or receipt["runtime_executed"] is not False or
                receipt["ir_sources"] != sources):
            raise ValueError("comparison provenance mismatch")
        addresses = [row["address"] for row in projection["writes"]]
        prod, hashes, comments = production_inventory(elf, game, sources, recomp_hash, addresses)
        ir = directory / "projected" / "ir"
        marker = ir / "ee_functions.json"
        if shared_ir.digest(marker) != receipt["arms"]["projected"]["metadata_sha256"]:
            raise ValueError("candidate metadata mismatch")
        candidate = shared_ir.read_json(marker)
        cold, cold_comments = scan_modules(ir, candidate, addresses)
        report = {"schema": "ps2-patch-gameplay-audit-v1", "comparison_key": key,
                  "production_modules": len(hashes), "cold_modules": len(cold),
                  "production_instruction_comments": comments,
                  "cold_instruction_comments": cold_comments,
                  "coverage_delta": coverage_delta(prod, candidate),
                  "inventory_delta_counts": {k: len(v) for k, v in inventory_delta(hashes, cold).items()},
                  "runtime_executed": False}
        print(json.dumps(report, indent=2))
    except (OSError, ValueError, KeyError, TypeError, RuntimeError) as error:
        parser.exit(1, f"Gameplay patch audit refused: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
