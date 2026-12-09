#!/usr/bin/env python3
"""Extend an isolated projected IR inventory with authenticated gameplay entries."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

from audit_ps2_patch_gameplay import coverage_delta, production_inventory
from audit_ps2_patch_ir import inspect_comparison, scan_modules
from compare_ps2_patch_ir import authenticate_projection, comparison_key, inventory_delta
from r5900_layout import GENERATED_DIR, RUNTIME_DIR, WORKSPACE_DIR
import run_game
import shared_ee_ir as shared_ir


def missing_entries(production, candidate):
    return [int(pc, 0) for pc in coverage_delta(production, candidate)["missing_dispatch_entries"]]


def extend_inventory(recomp, elf, work, metadata_path, production, *, append=None):
    append = append or run_game.batch_append_functions
    targets = missing_entries(production, shared_ir.read_json(metadata_path))
    # Preserve the known gameplay entry order, and keep later independent
    # entries available for their own lifts.
    for start in range(0, len(targets), 128):
        append(recomp, elf, work, metadata_path, targets[start:start + 128],
               reserved_entries=targets[start:])
    # Speculative siblings may have been skipped by the batch helper.
    # Retry genuinely missing entries individually; fail if one cannot lift.
    for pc in missing_entries(production, shared_ir.read_json(metadata_path)):
        append(recomp, elf, work, metadata_path, [pc])
    return targets


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--projection", required=True, type=Path)
    parser.add_argument("--comparison", required=True, type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--build-dir", type=Path, default=WORKSPACE_DIR / "build")
    parser.add_argument("--config", default="Release", choices=("Release", "Debug", "RelWithDebInfo", "MinSizeRel"))
    parser.add_argument("--ee-recomp", type=Path)
    parser.add_argument("--max-entries", type=int, default=1024)
    args = parser.parse_args()
    report, out = None, None
    try:
        elf = args.elf.resolve(strict=True)
        directory = args.comparison.resolve(strict=True)
        projection_dir = args.projection.resolve(strict=True)
        game, projection = authenticate_projection(elf, args.patch_dir, projection_dir)
        receipt = shared_ir.read_json(directory / "comparison.json")
        recomp = (args.ee_recomp or run_game.native_executable(
            args.build_dir, "ee_recomp", args.config)).resolve(strict=True)
        sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
        recomp_hash = shared_ir.digest(recomp)
        key = comparison_key(projection, recomp_hash, sources)
        expected = GENERATED_DIR / "patches" / game / key[:24]
        if (directory != expected or receipt["comparison_key"] != key or
                receipt["projection"] != projection or receipt["complete"] is not True or
                receipt["schema"] != "ps2-patch-ir-comparison-v1" or
                receipt["runtime_executed"] is not False or
                receipt["ir_sources"] != sources or
                receipt["input_hashes"]["recompiler"] != recomp_hash):
            raise ValueError("comparison provenance mismatch")
        inspect_comparison(directory, receipt)
        addresses = [row["address"] for row in projection["writes"]]
        production, prod_hashes, prod_comments = production_inventory(
            elf, game, sources, recomp_hash, addresses)
        cold_ir = directory / "projected" / "ir"
        cold_meta = shared_ir.read_json(cold_ir / "ee_functions.json")
        cold_hashes, _ = scan_modules(cold_ir, cold_meta, [])
        targets = missing_entries(production, cold_meta)
        if args.max_entries < 0 or len(targets) > args.max_entries:
            raise ValueError("gameplay entry count exceeds --max-entries")
        generation = hashlib.sha256(json.dumps({
            "comparison": key, "production_metadata": production,
            "production_ir": prod_hashes, "cold_ir": cold_hashes,
        }, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
        destination = directory / ("gameplay-" + generation[:16])
        if destination.exists() or destination.is_symlink():
            raise ValueError(f"gameplay generation already exists: {destination}")
        destination.mkdir(exist_ok=False)
        out = destination
        report = {"schema": "ps2-patch-gameplay-seed-v1", "complete": False,
                  "comparison_key": key, "generation_key": generation,
                  "production_modules": len(prod_hashes), "cold_modules": len(cold_hashes),
                  "cold_coverage_delta": coverage_delta(production, cold_meta),
                  "production_instruction_comments": prod_comments,
                  "runtime_executed": False}
        print(f"Gameplay generation: {out}", flush=True)
        ir = out / "ir"
        ir.mkdir()
        for name in cold_hashes:
            shutil.copyfile(cold_ir / name, ir / name)
        # The projected discovery cache is optional. Generate a new one
        # rather than accepting unauthenticated retained cache bytes.
        patched = (projection_dir / "patched.elf").resolve(strict=True)
        metadata_path = ir / "ee_functions.json"
        cold_meta["elf"] = shared_ir.relative_path(patched, ir)
        shared_ir.write_json(metadata_path, cold_meta)
        if scan_modules(ir, cold_meta, [])[0] != cold_hashes:
            raise ValueError("copied cold candidate changed")
        extend_inventory(recomp, patched, out, metadata_path, production)
        candidate = shared_ir.read_json(metadata_path)
        hashes, comments = scan_modules(ir, candidate, addresses)
        remaining = coverage_delta(production, candidate)
        report.update(candidate_modules=len(hashes),
                      candidate_instruction_comments=comments,
                      remaining_coverage_delta=remaining,
                      candidate_vs_production={k: len(v) for k, v in
                                               inventory_delta(prod_hashes, hashes).items()},
                      candidate_metadata_sha256=shared_ir.digest(metadata_path),
                      candidate_ir_sha256=hashes,
                      unobserved_instruction_comments=[pc for pc in addresses if not comments[pc]])
        if (production_inventory(elf, game, sources, recomp_hash, addresses) !=
                (production, prod_hashes, prod_comments) or
                authenticate_projection(elf, args.patch_dir, projection_dir) != (game, projection) or
                shared_ir.digest(recomp) != recomp_hash or
                run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) != sources or
                any(hashes.get(name) != digest for name, digest in cold_hashes.items())):
            raise ValueError("input inventory changed during seeding")
        report["complete"] = not (remaining["missing_dispatch_entries"] or
                                  remaining["missing_production_block_pcs"])
        print(f"Gameplay-seeded IR: {len(hashes)} modules; "
              f"missing production block PCs={len(remaining['missing_production_block_pcs'])}")
        return 0 if report["complete"] else 1
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        if report is not None:
            report["error"] = str(error)
        print(f"Gameplay patch seed refused: {error}", file=sys.stderr)
        return 1
    finally:
        if out is not None and report is not None:
            with (out / "gameplay-comparison.json").open("x", encoding="utf-8") as stream:
                json.dump(report, stream, indent=2)
                stream.write("\n")
            print(f"Report: {out / 'gameplay-comparison.json'}", flush=True)


if __name__ == "__main__":
    raise SystemExit(main())
