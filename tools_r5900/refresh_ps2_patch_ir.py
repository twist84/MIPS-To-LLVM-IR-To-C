#!/usr/bin/env python3
"""Matched, isolated D6 patch reconstruction and native reuse experiment."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time

import audit_ps2_patch_gameplay
import build_ps2_patch_objects
import compare_ps2_patch_ir
import seed_ps2_patch_gameplay
from audit_ps2_patch_gameplay import coverage_delta
from build_ps2_patch_objects import select_reusable
from compare_ps2_patch_ir import authenticate_projection, inventory_delta, discover
from r5900_layout import GENERATED_DIR, RUNTIME_DIR
from seed_ps2_patch_gameplay import extend_inventory, missing_entries
import run_game
import shared_ee_ir as shared_ir


def digest_json(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True,
                                    separators=(",", ":")).encode()).hexdigest()


def coverage_reference(metadata_path, receipt_path, original):
    """Historical metadata is a coverage requirement, never native provenance."""
    receipt = shared_ir.read_json(receipt_path)
    metadata = shared_ir.read_json(metadata_path)
    names = [Path(f["ir_path"]).name for f in metadata["functions"]]
    if (receipt.get("schema") != run_game.CACHE_SCHEMA or
            receipt.get("inputs", {}).get("ELF") != original["sha256"] or
            receipt.get("metadata_sha256") != shared_ir.digest(metadata_path) or
            len(names) != len(set(names)) or len(names) != metadata["function_count"] or
            set(names) != set(receipt["ir_hashes"])):
        raise ValueError("historical coverage receipt mismatch")
    return metadata


def exact_owners(metadata, addresses):
    wanted = {int(address, 0): address for address in addresses}
    owners = {address: [] for address in addresses}
    for fn in metadata["functions"]:
        pcs = [int(pc, 0) for pc in fn["owned_instruction_pcs"]]
        if (len(pcs) != len(set(pcs)) or len(pcs) != fn["insn_count"] or
                any(pc < 0 or pc > 0xfffffffc or pc & 3 for pc in pcs)):
            raise ValueError("invalid exact instruction ownership")
        for pc in set(pcs) & wanted.keys():
            owners[wanted[pc]].append(Path(fn["ir_path"]).name)
    return {address: sorted(names) for address, names in owners.items()}


def check_delta(left, right, left_hashes, right_hashes, writes):
    delta = inventory_delta(left_hashes, right_hashes)
    addresses = [row["address"] for row in writes
                 if row["executable"] and row["old_word"] != row["new_word"]]
    owners = {"original": exact_owners(left, addresses),
              "projected": exact_owners(right, addresses)}
    affected = {name for arm in owners.values() for names in arm.values() for name in names}
    changed = set(delta["changed"] + delta["added"] + delta["removed"])
    return {"delta": delta, "owners": owners,
            "uncovered": [pc for pc in addresses if not owners["projected"][pc]],
            "unchanged_affected": sorted(affected - changed),
            "unattributed_changes": sorted(changed - affected),
            "lost_blocks": sorted(run_game.covered_pcs(left) - run_game.covered_pcs(right))}


def native_identity(opt):
    import verify_ir
    return {"llvm_version": ".".join(map(str, verify_ir.llvm.llvm_version_info)),
              "target_triple": verify_ir.llvm.get_default_triple(),
              "optimization_level": opt,
              "backend_optimization_level": verify_ir.backend_opt(opt),
              "ir_pipeline": verify_ir.ir_pipeline_id(opt),
              "native_target": verify_ir.native_target_identity(opt)}


def tooling_identity(native):
    modules = [sys.modules[__name__], run_game, shared_ir, audit_ps2_patch_gameplay,
               build_ps2_patch_objects, compare_ps2_patch_ir, seed_ps2_patch_gameplay]
    if native:
        import verify_ir
        modules.append(verify_ir)
    return {Path(module.__file__).name: shared_ir.digest(Path(module.__file__))
            for module in modules}


def emit_native(out, hashes, opt, jobs, sample):
    """Fresh control objects; seed only hash-identical compatible candidates."""
    import verify_ir
    target = native_identity(opt)
    emitter = Path(verify_ir.__file__).resolve()
    emitter_hash = shared_ir.digest(emitter)
    delta = inventory_delta(hashes["original"], hashes["projected"])
    selected = set(delta["changed"] + delta["added"] + delta["removed"])
    if sample is not None:
        selected.update(delta["unchanged"][:sample])
    else:
        selected.update(delta["unchanged"])
    snapshots = {arm: {name: digest for name, digest in rows.items() if name in selected}
                 for arm, rows in hashes.items()}
    timings = {}
    control = out / "original" / "objects"
    candidate = out / "projected" / "objects"

    def emit(arm, directory, incremental):
        ir = out / arm / "ir"
        patterns = [str(ir / "*.ll")] if sample is None else [str(ir / name) for name in sorted(snapshots[arm])]
        start = time.monotonic()
        with (out / f"native-{arm}.log").open("xb") as log:
            subprocess.run([sys.executable, str(emitter), *patterns,
                            f"--emit-dir={directory}", f"--emit-opt={opt}", f"--jobs={jobs}",
                            *(["--incremental"] if incremental else [])],
                           stdout=log, stderr=subprocess.STDOUT, check=True)
        timings[arm] = time.monotonic() - start
        return shared_ir.read_json(directory / "objects.json")

    manifest = emit("original", control, False)
    reusable, misses = select_reusable(manifest, snapshots["original"],
                                       snapshots["projected"], control, target)
    candidate.mkdir()
    seeds = []
    for name, row in sorted(reusable.items()):
        data = (control / row["object"]).read_bytes()
        if hashlib.sha256(data).hexdigest() != row["sha256"]:
            raise ValueError("control object changed during reuse")
        with (candidate / row["object"]).open("xb") as stream:
            stream.write(data)
        seeds.append(dict(row, input=verify_ir.relative_input(out / "projected" / "ir" / name, candidate)))
    shared_ir.write_json(candidate / "objects.json", {
        **target, "path_format": "manifest-relative-v1", "complete": True,
        "object_count": len(seeds), "input_module_count": len(seeds),
        "object_bytes": sum(row["size_bytes"] for row in seeds), "objects": seeds})
    final = emit("projected", candidate, True)
    rows, remaining = select_reusable(final, snapshots["projected"],
                                      snapshots["projected"], candidate, target)
    control_rows, control_misses = select_reusable(manifest, snapshots["original"],
                                                   snapshots["original"], control, target)
    if (remaining or control_misses or len(control_rows) != len(snapshots["original"]) or
            any(rows[name]["sha256"] != row["sha256"] for name, row in reusable.items()) or
            shared_ir.digest(emitter) != emitter_hash or
            shared_ir.read_json(control / "objects.json") != manifest):
        raise ValueError("native reuse verification failed")
    return {"complete": sample is None, "sample_unchanged": sample,
            "target": target, "emitter_sha256": emitter_hash,
            "control_objects": manifest["object_count"], "candidate_objects": final["object_count"],
            "reused": len(reusable), "emitted": len(misses), "misses": misses,
            "control_bytes": manifest["object_bytes"], "candidate_bytes": final["object_bytes"],
            "manifest_sha256": {arm: shared_ir.digest(path / "objects.json") for arm, path in
                                (("original", control), ("projected", candidate))},
            "seconds": timings, "linked": False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--projection", required=True, type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--ee-recomp", required=True, type=Path)
    parser.add_argument("--coverage-metadata", required=True, type=Path)
    parser.add_argument("--coverage-receipt", required=True, type=Path)
    parser.add_argument("--max-entries", type=int, default=1024)
    parser.add_argument("--native", action="store_true")
    parser.add_argument("--sample-unchanged", type=int, help="Bounded native pilot; omit for full emission")
    parser.add_argument("--opt", type=int, choices=range(6), default=5)
    parser.add_argument("--jobs", type=int, choices=range(1, 33), default=4)
    args = parser.parse_args()
    out = report = None
    try:
        if args.sample_unchanged is not None and (not args.native or args.sample_unchanged < 0):
            raise ValueError("sample requires --native and a nonnegative count")
        elf, recomp, projection = (p.resolve(strict=True) for p in (args.elf, args.ee_recomp, args.projection))
        game, receipt = authenticate_projection(elf, args.patch_dir, projection)
        production = coverage_reference(args.coverage_metadata, args.coverage_receipt, receipt["original_elf"])
        inputs = {"projection": receipt, "recompiler": shared_ir.digest(recomp),
                  "sources": run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR),
                  "coverage_metadata": shared_ir.digest(args.coverage_metadata),
                  "coverage_receipt": shared_ir.digest(args.coverage_receipt),
                  "policy": {"cold": ["--jump-table-pilot"], "append": "default-batch-128-production-order"},
                  "tooling": tooling_identity(args.native),
                  "native": args.native, "sample": args.sample_unchanged, "opt": args.opt,
                  "native_target": native_identity(args.opt) if args.native else None,
                  "jobs": args.jobs, "max_entries": args.max_entries}
        key = digest_json(inputs)
        root = GENERATED_DIR / "patches" / game
        root.mkdir(parents=True, exist_ok=True)
        if root.resolve() != root.absolute():
            raise ValueError("redirected patch output root")
        destination = root / ("matched-" + key[:24])
        if any(destination == p or destination in p.parents or p in destination.parents
               for p in (elf, recomp, projection, args.patch_dir.resolve(),
                         args.coverage_metadata.resolve(), args.coverage_receipt.resolve())):
            raise ValueError("output overlaps inputs")
        destination.mkdir(exist_ok=False)
        out = destination
        report = {"schema": "ps2-matched-patch-ir-v1", "key": key, "inputs": inputs,
                  "complete": False, "runtime_executed": False, "arms": {}}
        metadata, hashes = {}, {}
        for arm, image in (("original", elf), ("projected", projection / "patched.elf")):
            meta, h, summary = discover(recomp, image, out / arm, 3600, flags=("--jump-table-pilot",))
            metadata[arm], hashes[arm] = meta, h
            report["arms"][arm] = {"cold": summary, "cold_coverage": coverage_delta(production, meta)}
        report["cold"] = check_delta(metadata["original"], metadata["projected"],
                                     hashes["original"], hashes["projected"], receipt["writes"])
        orders = {arm: missing_entries(production, meta) for arm, meta in metadata.items()}
        if orders["original"] != orders["projected"]:
            raise ValueError("cold arms require different gameplay reconstruction orders")
        if args.max_entries < 0 or len(orders["original"]) > args.max_entries:
            raise ValueError("gameplay reconstruction exceeds --max-entries")
        report["seed_order"] = orders["original"]
        for arm, image in (("original", elf), ("projected", projection / "patched.elf")):
            work = out / arm
            ir = work / "ir"
            marker = ir / "ee_functions.json"
            cold = hashes[arm]
            extend_inventory(recomp, image, work, marker, production)
            metadata[arm] = shared_ir.read_json(marker)
            hashes[arm] = run_game.hash_ir_modules(ir, metadata[arm]["functions"], require_owned_directory=True)
            if any(hashes[arm].get(name) != value for name, value in cold.items()):
                raise ValueError("gameplay reconstruction modified cold IR")
            coverage = coverage_delta(production, metadata[arm])
            report["arms"][arm].update(modules=len(hashes[arm]), coverage=coverage,
                                       metadata_sha256=shared_ir.digest(marker), ir_sha256=hashes[arm])
            if coverage["missing_dispatch_entries"] or coverage["missing_production_block_pcs"]:
                raise ValueError("gameplay coverage incomplete")
        result = check_delta(metadata["original"], metadata["projected"], hashes["original"],
                             hashes["projected"], receipt["writes"])
        report["seeded"] = result
        import llvmlite.binding as llvm
        verified = []
        for name in result["delta"]["changed"] + result["delta"]["added"]:
            module = llvm.parse_assembly((out / "projected" / "ir" / name).read_text(encoding="utf-8"))
            module.verify()
            verified.append(name)
        report["verified"] = verified
        if result["uncovered"] or result["unchanged_affected"] or result["unattributed_changes"] or result["lost_blocks"]:
            raise ValueError("patch delta requires ownership or coverage investigation")
        if args.native:
            report["native"] = emit_native(out, hashes, args.opt, args.jobs, args.sample_unchanged)
            if report["native"]["target"] != inputs["native_target"]:
                raise ValueError("native target changed")
        for arm, meta in metadata.items():
            ir = out / arm / "ir"
            if (run_game.hash_ir_modules(ir, meta["functions"], require_owned_directory=True) != hashes[arm] or
                    shared_ir.digest(ir / "ee_functions.json") != report["arms"][arm]["metadata_sha256"]):
                raise ValueError("matched inventory changed")
        if (authenticate_projection(elf, args.patch_dir, projection) != (game, receipt) or
                shared_ir.digest(recomp) != inputs["recompiler"] or
                run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR) != inputs["sources"] or
                shared_ir.digest(args.coverage_metadata) != inputs["coverage_metadata"] or
                shared_ir.digest(args.coverage_receipt) != inputs["coverage_receipt"] or
                tooling_identity(args.native) != inputs["tooling"] or
                (args.native and native_identity(args.opt) != inputs["native_target"])):
            raise ValueError("matched comparison inputs changed")
        report["complete"] = True
        return 0
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, ImportError, subprocess.SubprocessError) as error:
        if report is not None:
            report["error"] = str(error)
        print(f"Matched patch comparison refused: {error}", file=sys.stderr)
        return 1
    finally:
        if report is not None:
            with (out / "matched-comparison.json").open("x", encoding="utf-8") as stream:
                json.dump(report, stream, indent=2)
                stream.write("\n")
            print(f"Report: {out / 'matched-comparison.json'}", flush=True)


if __name__ == "__main__":
    raise SystemExit(main())
