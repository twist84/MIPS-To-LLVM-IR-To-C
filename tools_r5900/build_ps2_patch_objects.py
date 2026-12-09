#!/usr/bin/env python3
"""Audit and optionally emit an isolated native inventory for static patch IR.

No linking, publication into the production cache, or guest execution.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

from audit_ps2_patch_ir import inspect_comparison, scan_modules
from compare_ps2_patch_ir import authenticate_projection, comparison_key
from r5900_layout import GENERATED_DIR, RUNTIME_DIR, WORKSPACE_DIR
from audit_ps2_patch_gameplay import coverage_delta, production_inventory
import run_game
import shared_ee_ir as shared_ir
import patch_cache_store as module_store


def select_reusable(manifest, snapshot, candidate, objects, identity):
    """Check exact candidate IR and recorded object bytes; no path-based reuse."""
    if (manifest.get("complete") is not True or
            manifest.get("path_format") != "manifest-relative-v1" or
            any(manifest.get(k) != v for k, v in identity.items())):
        raise ValueError("incompatible native object manifest")
    rows = manifest["objects"]
    if (not isinstance(rows, list) or len(rows) != manifest["object_count"] or
            len(rows) != manifest["input_module_count"]):
        raise ValueError("incomplete object inventory")
    by_name = {}
    for row in rows:
        name = Path(row["input"]).name
        if (not name.endswith(".ll") or name in by_name or
                row["object"] != Path(name).stem + ".o" or
                not isinstance(row["size_bytes"], int) or row["size_bytes"] <= 0 or
                not isinstance(row["defined_symbols"], list) or
                not row["defined_symbols"] or
                not all(isinstance(s, str) and s for s in row["defined_symbols"]) or
                not all(re.fullmatch(r"[0-9a-f]{64}", str(row.get(k, "")))
                        for k in ("sha256", "ir_sha256"))):
            raise ValueError("malformed or duplicate object row")
        by_name[name] = row
    if ({name: row["ir_sha256"] for name, row in by_name.items()} != snapshot or
            sum(row["size_bytes"] for row in rows) != manifest["object_bytes"]):
        raise ValueError("object manifest differs from translation receipt")
    storage = module_store.View(objects)
    storage.validate({row['object']: row['sha256'] for row in rows})
    reusable, misses = {}, {}
    for name, digest in sorted(candidate.items()):
        row = by_name.get(name)
        if row is None or row["ir_sha256"] != digest:
            misses[name] = "missing" if row is None else "ir_changed"
            continue
        path = storage.resolve(row["object"], row["sha256"])
        if (path.is_symlink() or not path.is_file() or
                (storage.modules is None and path.resolve().parent != objects) or
                path.stat().st_size != row["size_bytes"] or
                shared_ir.digest(path) != row["sha256"]):
            misses[name] = "object_invalid"
            continue
        reusable[name] = row
    return reusable, misses


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--projection", required=True, type=Path)
    parser.add_argument("--comparison", required=True, type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--ee-recomp", type=Path)
    parser.add_argument("--build-dir", type=Path, default=WORKSPACE_DIR / "build")
    parser.add_argument("--config", default="Release")
    parser.add_argument("--opt", type=int, choices=range(6), default=5)
    parser.add_argument("--emit", action="store_true")
    parser.add_argument("--max-emit", type=int, default=64)
    parser.add_argument("--jobs", type=int, choices=range(1, 33), default=8)
    args = parser.parse_args()
    report, out = None, None
    try:
        import verify_ir
        if args.max_emit < 0:
            raise ValueError("--max-emit must be nonnegative")
        elf = args.elf.resolve(strict=True)
        recomp = args.ee_recomp
        if recomp is None and (run_game.SOURCE_DIR / "include/ee/ee_fmac_policy.h").exists():
            recomp = run_game.native_executable(args.build_dir, "ee_recomp", args.config)
        directory = args.comparison.resolve(strict=True)
        game, projection = authenticate_projection(elf, args.patch_dir, args.projection)
        receipt = shared_ir.read_json(directory / "comparison.json")
        sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
        key = comparison_key(projection, receipt["input_hashes"]["recompiler"], sources)
        expected = GENERATED_DIR / "patches" / game / key[:24]
        if (directory != expected.resolve() or receipt["comparison_key"] != key or
                receipt["schema"] != "ps2-patch-ir-comparison-v1" or
                receipt["complete"] is not True or receipt["projection"] != projection or
                receipt["runtime_executed"] is not False or receipt["ir_sources"] != sources):
            raise ValueError("comparison provenance mismatch")
        evidence = inspect_comparison(directory, receipt)
        ir = (directory / "projected" / "ir").resolve(strict=True)
        meta = shared_ir.read_json(ir / "ee_functions.json")
        hashes, _ = scan_modules(ir, meta, [])
        work = (GENERATED_DIR / game / "ee").resolve(strict=True)
        if work != GENERATED_DIR / game / "ee":
            raise ValueError("redirected production cache")
        objects = work / "objects"
        if objects.resolve(strict=True) != objects:
            raise ValueError("redirected production objects")
        snapshot_path = work / "translation-cache.json"
        manifest_path = objects / "objects.json"
        snapshot = shared_ir.read_json(snapshot_path)
        manifest = shared_ir.read_json(manifest_path)
        target = {"llvm_version": ".".join(map(str, verify_ir.llvm.llvm_version_info)),
                  "target_triple": verify_ir.llvm.get_default_triple(),
                  "optimization_level": args.opt,
                  "backend_optimization_level": verify_ir.backend_opt(args.opt),
                  "ir_pipeline": verify_ir.ir_pipeline_id(args.opt),
                  "native_target": verify_ir.native_target_identity(args.opt)}
        saved_inputs = snapshot["inputs"]
        if (snapshot.get("schema") != run_game.CACHE_SCHEMA or
                saved_inputs.get("ELF") != projection["original_elf"]["sha256"] or
                saved_inputs.get("ee_recomp") != receipt["input_hashes"]["recompiler"] or
                snapshot.get("emit_opt") != args.opt or
                snapshot.get("native_target") != target["native_target"] or
                snapshot.get("ir_pipeline") != target["ir_pipeline"] or
                not shared_ir.matching_sources(snapshot.get("ir_sources"), sources)):
            raise ValueError("production translation provenance differs; do not rebuild it for this pilot")
        emitter = Path(verify_ir.__file__)
        emitter_source = shared_ir.fingerprint_sources(
            [("tools/verify_ir.py", emitter)], binary_keys=set())
        if not shared_ir.fingerprint_matches(saved_inputs.get("tools/verify_ir.py"),
                                            emitter_source, "tools/verify_ir.py"):
            raise ValueError("production native emitter differs")
        source_hashes = {"snapshot": shared_ir.digest(snapshot_path),
                         "manifest": shared_ir.digest(manifest_path)}
        reusable, misses = select_reusable(manifest, snapshot["ir_hashes"],
                                           hashes, objects, target)
        report = {"schema": "ps2-patch-native-object-pilot-v1",
                  "comparison_key": key, "source_receipts": source_hashes,
                  "target": target, "candidate_modules": len(hashes),
                  "reusable_count": len(reusable), "pending_count": len(misses),
                  "pending": misses,
                  "unobserved_instruction_comments":
                      evidence["unobserved_projected_instruction_comments"],
                  "emission_complete": False, "runtime_executed": False,
                  "linked": False}
        prod, _, _ = production_inventory(elf, game, sources,
                                          receipt["input_hashes"]["recompiler"], [])
        coverage = coverage_delta(prod, meta)
        report["production_coverage_delta"] = coverage
        if not args.emit:
            print(json.dumps(report, indent=2))
            report = None
            return 0
        if coverage["missing_dispatch_entries"] or coverage["missing_production_block_pcs"]:
            raise ValueError("cold candidate omits production gameplay coverage")
        if len(misses) > args.max_emit:
            raise ValueError(f"{len(misses)} misses exceed --max-emit={args.max_emit}")
        destination = directory / f"native-o{args.opt}"
        if destination.exists() or destination.is_symlink():
            raise ValueError("native pilot requires a fresh destination")
        destination.mkdir(exist_ok=False)
        out = destination
        emit_dir = out / "objects"
        emit_dir.mkdir()
        seeds = []
        for name, row in sorted(reusable.items()):
            data = (objects / row["object"]).read_bytes()
            if hashlib.sha256(data).hexdigest() != row["sha256"]:
                raise ValueError("reusable object changed during copy")
            with (emit_dir / row["object"]).open("xb") as stream:
                stream.write(data)
            seeds.append(dict(row, input=verify_ir.relative_input(ir / name, emit_dir)))
        shared_ir.write_json(emit_dir / "objects.json", {
            **target, "path_format": "manifest-relative-v1", "complete": True,
            "object_count": len(seeds), "input_module_count": len(seeds),
            "object_bytes": sum(row["size_bytes"] for row in seeds), "objects": seeds})
        # Existing verifier rechecks candidate IR/object hashes before reuse.
        with (out / "emission.log").open("wb") as log:
            subprocess.run([sys.executable, str(emitter), str(ir / "*.ll"),
                            f"--emit-dir={emit_dir}", f"--emit-opt={args.opt}",
                            "--incremental", f"--jobs={args.jobs}"],
                           stdout=log, stderr=subprocess.STDOUT, check=True)
        final_manifest = shared_ir.read_json(emit_dir / "objects.json")
        final_rows, remaining = select_reusable(final_manifest, hashes, hashes,
                                                emit_dir, target)
        if (remaining or len(final_rows) != len(hashes) or
                any(final_rows[name]["sha256"] != row["sha256"]
                    for name, row in reusable.items()) or
                scan_modules(ir, meta, [])[0] != hashes or
                source_hashes != {"snapshot": shared_ir.digest(snapshot_path),
                                  "manifest": shared_ir.digest(manifest_path)} or
                authenticate_projection(elf, args.patch_dir, args.projection) != (game, projection)):
            raise ValueError("native pilot inventory or inputs changed")
        report.update(emission_complete=True,
                      final_manifest_sha256=shared_ir.digest(emit_dir / "objects.json"))
        print(json.dumps(report, indent=2))
    except (OSError, ValueError, KeyError, TypeError, RuntimeError,
            ImportError, subprocess.SubprocessError) as error:
        if out is not None and report is not None:
            report["error"] = str(error)
        print(f"Patch native pilot refused: {error}", file=sys.stderr)
        return 1
    finally:
        if out is not None and report is not None:
            with (out / "native-comparison.json").open("x", encoding="utf-8") as stream:
                json.dump(report, stream, indent=2)
                stream.write("\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
