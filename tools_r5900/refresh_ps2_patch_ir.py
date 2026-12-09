#!/usr/bin/env python3
"""Matched, isolated D6 patch reconstruction and native reuse experiment."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time
import tempfile
import shutil

import audit_ps2_patch_gameplay
import build_ps2_patch_objects
import project_ps2_patches
import compare_ps2_patch_ir
import seed_ps2_patch_gameplay
from audit_ps2_patch_gameplay import coverage_delta
from build_ps2_patch_objects import select_reusable
from compare_ps2_patch_ir import authenticate_projection, inventory_delta, discover
from r5900_layout import GENERATED_DIR, RUNTIME_DIR
from seed_ps2_patch_gameplay import extend_inventory, missing_entries
import run_game
import shared_ee_ir as shared_ir
import patch_cache_store as module_store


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


def direct_target(pc, word, opcode):
    return (((pc + 4) & 0xf0000000) | ((word & 0x03ffffff) << 2)
            if word >> 26 == opcode else None)


def tail_transfers(left, right, delta, writes, owners):
    """Recognize only straight-line injected JAL wrappers ending in a J tail."""
    if not delta["removed"] or not delta["added"]:
        return []
    old = {Path(fn["ir_path"]).name: fn for fn in left["functions"]}
    new = {Path(fn["ir_path"]).name: fn for fn in right["functions"]}
    rows = {int(row["address"], 0): row for row in writes if row["executable"]}
    changed_pcs = {pc for pc, row in rows.items() if row["old_word"] != row["new_word"]}
    def pcs(fn, key):
        return {int(pc, 0) for pc in fn[key]}
    transfers = []
    for removed in delta["removed"]:
        original = old[removed]
        entry = int(original["vaddr"], 0)
        original_pcs = pcs(original, "owned_instruction_pcs")
        blocks = pcs(original, "block_pcs")
        if entry not in blocks or not blocks <= original_pcs or original_pcs & changed_pcs:
            continue
        candidates = []
        for added in delta["added"]:
            wrapper = new[added]
            start = int(wrapper["vaddr"], 0)
            extra = pcs(wrapper, "owned_instruction_pcs") - original_pcs
            if (not original_pcs <= pcs(wrapper, "owned_instruction_pcs") or
                    pcs(wrapper, "block_pcs") != blocks | {start} or start in original_pcs or
                    not extra or min(extra) != start or max(extra) - start > 256 or
                    extra != set(range(start, max(extra) + 4, 4)) or not extra <= rows.keys()):
                continue
            tail = max(extra) - 4
            if (tail < start or any(int(rows[pc]["old_word"], 0) != 0 for pc in extra) or
                    direct_target(tail, int(rows[tail]["new_word"], 0), 2) != entry or
                    int(rows[tail + 4]["new_word"], 0) != 0):
                continue
            # No control transfers or other unsupported instructions inside the wrapper prefix.
            # Only non-trapping integer shifts, addu and addiu are accepted for now.
            def straight(word):
                if word >> 26 == 9:
                    return (word >> 16) & 31 != 31
                return (word >> 26 == 0 and (word & 63) in (0, 2, 3, 33) and
                        (word >> 11) & 31 != 31)
            if any(not straight(int(rows[pc]["new_word"], 0)) for pc in extra if pc < tail):
                continue
            redirects = []
            for pc, row in rows.items():
                if (direct_target(pc, int(row["old_word"], 0), 3) == entry and
                        direct_target(pc, int(row["new_word"], 0), 3) == start and
                        set(owners["original"].get(row["address"], [])) &
                        set(owners["projected"].get(row["address"], []))):
                    redirects.append(row["address"])
            if redirects:
                candidates.append({"removed": removed, "owner": added, "entry": f"0x{entry:08X}",
                                   "wrapper": f"0x{start:08X}", "tail": f"0x{tail:08X}",
                                   "redirects": sorted(redirects), "retained_instructions": len(original_pcs),
                                   "retained_blocks": len(blocks)})
        if len(candidates) == 1:
            transfers.append(candidates[0])
    return [row for row in transfers if sum(other["owner"] == row["owner"] for other in transfers) == 1]


def check_delta(left, right, left_hashes, right_hashes, writes):
    delta = inventory_delta(left_hashes, right_hashes)
    addresses = [row["address"] for row in writes
                 if row["executable"] and row["old_word"] != row["new_word"]]
    owners = {"original": exact_owners(left, addresses),
              "projected": exact_owners(right, addresses)}
    affected = {name for arm in owners.values() for names in arm.values() for name in names}
    changed = set(delta["changed"] + delta["added"] + delta["removed"])
    transfers = tail_transfers(left, right, delta, writes, owners)
    affected.update(row["removed"] for row in transfers)
    return {"delta": delta, "owners": owners,
            **({"tail_transfers": transfers} if transfers else {}),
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
               build_ps2_patch_objects, compare_ps2_patch_ir, seed_ps2_patch_gameplay,
               project_ps2_patches, module_store]
    if native:
        import verify_ir
        modules.append(verify_ir)
    result = {Path(module.__file__).name: shared_ir.digest(Path(module.__file__))
              for module in modules}
    for name in ("elf_patch_projection.py", "ps2_patches.py"):
        result[name] = shared_ir.digest(Path(__file__).resolve().parents[1] / "common" / name)
    return result


# Only this reviewed predecessor is compatible with the new control reuse path.
# Its unpatched discovery and native emitter are identical to this revision.
LEGACY_CONTROL_TOOL = "0d76aa98a7c5842b3104455032494e8bfaa08756412eb480cf55e0bdfb21fa1c"


# Storage-only predecessors: accept their original receipts only if every
# other tool, source and compiler identity still matches exactly.
STORAGE_PREDECESSORS = {
    "refresh_ps2_patch_ir.py": {
        "26a2f1fdcfcbebd39c8c9d4198f1c9f73ca49aff01766f38dec729752cdedac4",
        "193c103f257ac43af59ef9d367d59e837b05631ee1a5dcac77186f30371a53c8"},
    "run_game.py": {
        "31ee5f617ff7b93ba846994a3d05eebd9cb7c0d6bc5217b4dddbf4e49146b251",
        "4a8e95bb0ff92a58ff3c5aa9317f2251d944e07af23c0d1b26fc87ff07786d41"},
    "build_ps2_patch_objects.py": {
        "7feb4289801d150b2b066da9fbe99340b55b6ff1fed275559b33b8bca5a24de2",
        "c14759a49ea443b0b13da75a1c246429a430502b8469dee81243850bb739adf6"},
}


def storage_tooling(saved, current):
    result = dict(saved)
    if "patch_cache_store.py" not in result and all(
            result.get(name) in values for name, values in STORAGE_PREDECESSORS.items()):
        for name in (*STORAGE_PREDECESSORS, "patch_cache_store.py"):
            result[name] = current[name]
    return result


def control_receipt(source, inputs):
    """Authenticate a prior full matched control, independent of selected patches."""
    marker = source / "matched-comparison.json"
    if marker.is_symlink() or marker.resolve(strict=True) != marker:
        raise ValueError("redirected control receipt")
    record = shared_ir.read_json(marker)
    saved, native = record["inputs"], record["native"]
    tooling = storage_tooling(saved["tooling"], inputs["tooling"])
    if tooling.get("refresh_ps2_patch_ir.py") in (LEGACY_CONTROL_TOOL,
                                                    "ea102bd96239b98b958738db18e79586e0aba419eb8a0477a1786bee0858b2e7",
                                                    "0fd8084d8057feccd5c86f1ee58774d8f64e549d37d7d7172c65c789adb85d6b"):
        tooling["refresh_ps2_patch_ir.py"] = inputs["tooling"]["refresh_ps2_patch_ir.py"]
        if tooling.get("compare_ps2_patch_ir.py") == "c0826fdc68835181e01f1d39a60752e0aa13249e81111fb45ec8fbe426203a62":
            tooling["compare_ps2_patch_ir.py"] = inputs["tooling"]["compare_ps2_patch_ir.py"]
            for name in ("project_ps2_patches.py", "elf_patch_projection.py", "ps2_patches.py"):
                if name not in tooling:
                    tooling[name] = inputs["tooling"][name]
    if (record["schema"] != "ps2-matched-patch-ir-v1" or record["complete"] is not True or
            record["runtime_executed"] is not False or record["key"] != digest_json(saved) or
            source.name != "matched-" + record["key"][:24] or
            saved["projection"]["original_elf"] != inputs["projection"]["original_elf"] or
            any(saved[key] != inputs[key] for key in ("recompiler", "sources", "coverage_metadata",
                                                     "coverage_receipt", "policy", "opt", "native_target")) or
            tooling != inputs["tooling"] or saved["native"] is not True or saved["sample"] is not None or
            native["complete"] is not True or native["sample_unchanged"] is not None or
            native["target"] != inputs["native_target"] or
            native["emitter_sha256"] != inputs["tooling"]["verify_ir.py"]):
        raise ValueError("incompatible persistent control generation")
    return record, shared_ir.digest(marker)


def load_control(source, inputs, original_hashes):
    record, receipt_hash = control_receipt(source, inputs)
    if receipt_hash != inputs["control"]["receipt_sha256"] or record["key"] != inputs["control"]["key"]:
        raise ValueError("persistent control receipt changed")
    arm, native = record["arms"]["original"], record["native"]
    ir, objects = source / "original" / "ir", source / "original" / "objects"
    marker, manifest_path = ir / "ee_functions.json", objects / "objects.json"
    for path in (ir, objects, marker, manifest_path):
        if path.resolve(strict=True) != path:
            raise ValueError("redirected persistent control")
    metadata = shared_ir.read_json(marker)
    hashes = run_game.hash_ir_modules(ir, metadata["functions"], require_owned_directory=True)
    if (hashes != original_hashes or hashes != arm["ir_sha256"] or
            len(hashes) != arm["modules"] or len(hashes) != metadata["function_count"] or
            shared_ir.digest(marker) != arm["metadata_sha256"] or
            shared_ir.digest(manifest_path) != native["manifest_sha256"]["original"] or
            arm["coverage"]["missing_dispatch_entries"] or arm["coverage"]["missing_production_block_pcs"]):
        raise ValueError("persistent control IR or receipt differs from fresh control")
    manifest = shared_ir.read_json(manifest_path)
    rows, misses = select_reusable(manifest, hashes, hashes, objects, inputs["native_target"])
    if misses or len(rows) != len(hashes) or native["control_objects"] != len(rows):
        raise ValueError("persistent control object integrity failure")
    return manifest, rows


def copy_control_objects(rows, source, target, ir_dir, identity):
    import verify_ir
    target.mkdir()
    seeds = []
    view = module_store.View(source)
    for name, row in sorted(rows.items()):
        data = view.resolve(row["object"], row["sha256"]).read_bytes()
        if len(data) != row["size_bytes"] or hashlib.sha256(data).hexdigest() != row["sha256"]:
            raise ValueError("control object changed during reuse")
        with (target / row["object"]).open("xb") as stream:
            stream.write(data)
        seeds.append(dict(row, input=verify_ir.relative_input(ir_dir / name, target)))
    manifest = {**identity, "path_format": "manifest-relative-v1", "complete": True,
                "object_count": len(seeds), "input_module_count": len(seeds),
                "object_bytes": sum(row["size_bytes"] for row in seeds), "objects": seeds}
    shared_ir.write_json(target / "objects.json", manifest)
    return manifest


def shared_objects(rows, target, ir_dir, identity):
    """Publish only the manifest and references, never copy unchanged objects."""
    import verify_ir
    target.mkdir()
    game = module_store.scope(target)
    records = []
    references = {}
    for name, (row, path) in sorted(rows.items()):
        if path.stat().st_size != row["size_bytes"]:
            raise ValueError("shared object size mismatch")
        module_store.store_blob(game, "objects", row["sha256"], path)
        records.append(dict(row, input=verify_ir.relative_input(ir_dir / name, target)))
        references[row["object"]] = row["sha256"]
    manifest = {**identity, "path_format": "manifest-relative-v1", "complete": True,
                "object_count": len(records), "input_module_count": len(records),
                "object_bytes": sum(row["size_bytes"] for row in records), "objects": records}
    shared_ir.write_json(target / "objects.json", manifest)
    module_store.write_index(target, references)
    return manifest


def emit_native(out, hashes, opt, jobs, sample, *, prior=None, inputs=None, sparse=False):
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

    sparse = sparse and sample is None

    def share_rows(rows, source):
        view = module_store.View(source)
        return {name: (row, view.resolve(row["object"], row["sha256"]))
                for name, row in rows.items()}

    if prior is None:
        manifest = emit("original", control, False)
        if sparse:
            module_store.compact(control, {r["object"]: r["sha256"] for r in manifest["objects"]},
                                 sizes={r["object"]: r["size_bytes"] for r in manifest["objects"]},
                                 apply=True)
    else:
        if sample is not None or inputs is None:
            raise ValueError("persistent control requires a full native generation")
        start = time.monotonic()
        source_manifest, source_rows = load_control(prior, inputs, snapshots["original"])
        if sparse:
            manifest = shared_objects(share_rows(source_rows, prior / "original" / "objects"),
                                      control, out / "original" / "ir", target)
        else:
            manifest = copy_control_objects(source_rows, prior / "original" / "objects", control,
                                            out / "original" / "ir", target)
        timings["original"] = 0.0
        timings["control_validation_and_copy"] = time.monotonic() - start
    reusable, misses = select_reusable(manifest, snapshots["original"],
                                       snapshots["projected"], control, target)
    if sparse:
        start = time.monotonic()
        projected_ir = out / "projected" / "ir"
        effective = share_rows(reusable, control)
        # Stage only changed/new IR in a fresh compiler directory. The
        # ordinary emitter never writes into a shared object inventory.
        with tempfile.TemporaryDirectory(prefix=".native-delta-", dir=out) as temporary:
            stage = Path(temporary)
            if misses:
                for name in sorted(misses):
                    shutil.copyfile(projected_ir / name, stage / name)
                emitted = stage / "objects"
                with (out / "native-projected.log").open("xb") as log:
                    subprocess.run([sys.executable, str(emitter), str(stage / "*.ll"),
                                    f"--emit-dir={emitted}", f"--emit-opt={opt}", f"--jobs={jobs}"],
                                   stdout=log, stderr=subprocess.STDOUT, check=True)
                pending = {name: snapshots["projected"][name] for name in misses}
                delta_manifest = shared_ir.read_json(emitted / "objects.json")
                delta_rows, remaining = select_reusable(delta_manifest, pending, pending, emitted, target)
                if remaining or set(delta_rows) != set(misses):
                    raise ValueError("sparse delta emission incomplete")
                effective.update(share_rows(delta_rows, emitted))
            final = shared_objects(effective, candidate, projected_ir, target)
        timings["projected"] = time.monotonic() - start
    else:
        copy_control_objects(reusable, control, candidate, out / "projected" / "ir", target)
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
    if prior is not None:
        rechecked, _ = load_control(prior, inputs, snapshots["original"])
        if rechecked != source_manifest:
            raise ValueError("persistent control changed during emission")
    return {"complete": sample is None, "sample_unchanged": sample,
            "control_reused": len(snapshots["original"]) if prior is not None else 0,
            "control_emitted": 0 if prior is not None else len(snapshots["original"]),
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
    parser.add_argument("--reuse-control", type=Path, help="Prior complete matched generation; exact original IR and native compatibility required")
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
                  "sources": run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp),
                  "coverage_metadata": shared_ir.digest(args.coverage_metadata),
                  "coverage_receipt": shared_ir.digest(args.coverage_receipt),
                  "policy": {"cold": ["--jump-table-pilot"], "append": "default-batch-128-production-order"},
                  "tooling": tooling_identity(args.native),
                  "native": args.native, "sample": args.sample_unchanged, "opt": args.opt,
                  "native_target": native_identity(args.opt) if args.native else None,
                  "jobs": args.jobs, "max_entries": args.max_entries}
        prior = None
        if args.reuse_control is not None:
            if not args.native or args.sample_unchanged is not None:
                raise ValueError("--reuse-control requires full --native emission")
            prior = args.reuse_control.resolve(strict=True)
            if prior.parent != (GENERATED_DIR / "patches" / game).resolve(strict=True):
                raise ValueError("persistent control must be an isolated matched generation for this game")
            old, old_digest = control_receipt(prior, inputs)
            inputs["control"] = {"key": old["key"], "receipt_sha256": old_digest}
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
            report["native"] = emit_native(out, hashes, args.opt, args.jobs, args.sample_unchanged,
                                           prior=prior, inputs=inputs, sparse=True)
            if report["native"]["target"] != inputs["native_target"]:
                raise ValueError("native target changed")
        for arm, meta in metadata.items():
            ir = out / arm / "ir"
            if (run_game.hash_ir_modules(ir, meta["functions"], require_owned_directory=True) != hashes[arm] or
                    shared_ir.digest(ir / "ee_functions.json") != report["arms"][arm]["metadata_sha256"]):
                raise ValueError("matched inventory changed")
        if (authenticate_projection(elf, args.patch_dir, projection) != (game, receipt) or
                shared_ir.digest(recomp) != inputs["recompiler"] or
                run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) != inputs["sources"] or
                shared_ir.digest(args.coverage_metadata) != inputs["coverage_metadata"] or
                shared_ir.digest(args.coverage_receipt) != inputs["coverage_receipt"] or
                tooling_identity(args.native) != inputs["tooling"] or
                (args.native and native_identity(args.opt) != inputs["native_target"])):
            raise ValueError("matched comparison inputs changed")
        # IR generation still performs full independent discovery/coverage
        # validation. Retain only unique verified module bytes afterward.
        if args.sample_unchanged is None:
            for arm in ("original", "projected"):
                module_store.compact(out / arm / "ir", hashes[arm], apply=True)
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
