#!/usr/bin/env python3
"""Authenticate a static projection and compare isolated EE IR inventories."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

from r5900_layout import GENERATED_DIR, RUNTIME_DIR, WORKSPACE_DIR, game_identity
import run_game
import shared_ee_ir as shared_ir

sys.path.insert(0, str(WORKSPACE_DIR))
from common.elf_patch_projection import project_words
from common.ps2_patches import discover_pnach, parse_pnach, select_groups
from project_ps2_patches import identity


def authenticate_projection(elf, patch_dir, projection):
    key, original = game_identity(elf)
    source = elf.read_bytes()
    if identity(source) != original:
        raise ValueError("original ELF changed")
    path = discover_pnach(patch_dir, original["crc"])
    if path is None:
        raise ValueError("no matching original CRC patch")
    patch = parse_pnach(path.read_bytes())
    receipt = shared_ir.read_json(projection / "projection.json")
    groups = receipt["groups"]
    if not isinstance(groups, list) or not all(isinstance(name, str) for name in groups):
        raise ValueError("invalid group selection")
    projected, rows = project_words(source, select_groups(patch, groups))
    expected = {"schema": "ps2-static-patch-projection-v1",
                "original_elf": original, "patch_sha256": patch.sha256,
                "groups": [g.name for g in patch.groups if g.name in groups],
                "writes": rows, "projectable": True, "projected": True,
                "runtime_timing_implemented": False, "projected_elf": identity(projected)}
    if receipt != expected or (projection / "patched.elf").read_bytes() != projected:
        raise ValueError("projection receipt or projected bytes mismatch")
    return key, expected


def comparison_key(receipt, recomp_hash, sources):
    payload = {"schema": "ps2-patch-ir-comparison-v1",
               "projection": receipt, "recompiler_sha256": recomp_hash,
               "ir_sources": sources}
    return hashlib.sha256(json.dumps(payload, sort_keys=True,
                                    separators=(",", ":")).encode()).hexdigest()


def inventory_delta(control, candidate):
    common = control.keys() & candidate.keys()
    return {"unchanged": sorted(name for name in common if control[name] == candidate[name]),
            "changed": sorted(name for name in common if control[name] != candidate[name]),
            "added": sorted(candidate.keys() - control.keys()),
            "removed": sorted(control.keys() - candidate.keys())}


def owners(metadata, addresses):
    result = {address: [] for address in addresses}
    wanted = {int(address, 0): address for address in addresses}
    for function in metadata["functions"]:
        for pc in set(map(lambda value: int(value, 0), function.get("block_pcs", []))):
            if pc in wanted:
                result[wanted[pc]].append(Path(function["ir_path"]).name)
    return {address: sorted(names) for address, names in result.items()}


def discover(recomp, elf, directory, timeout, *, flags=()):
    ir = directory / "ir"
    directory.mkdir()
    with (directory / "discovery.log").open("wb") as log:
        subprocess.run([str(recomp), str(elf), str(ir), *flags], stdout=log,
                       stderr=subprocess.STDOUT, check=True, timeout=timeout)
    meta_path = ir / "ee_functions.json"
    shared_ir.normalize_metadata(meta_path, elf)
    metadata = shared_ir.read_json(meta_path)
    hashes = run_game.hash_ir_modules(ir, metadata["functions"], require_owned_directory=True)
    if not hashes or len(hashes) != metadata["function_count"]:
        raise ValueError("discovery inventory incomplete")
    pcs = run_game.covered_pcs(metadata)
    if run_game.elf_entry(elf) not in pcs:
        raise ValueError("discovery does not cover ELF entry")
    return metadata, hashes, {"modules": len(hashes), "unique_guest_pcs": len(pcs),
                              "metadata_sha256": shared_ir.digest(meta_path),
                              "ir_bytes": sum((ir / name).stat().st_size for name in hashes)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--projection", required=True, type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--build-dir", type=Path, default=WORKSPACE_DIR / "build")
    parser.add_argument("--config", default="Release", choices=("Release", "Debug", "RelWithDebInfo", "MinSizeRel"))
    parser.add_argument("--ee-recomp", type=Path, help="Explicit existing recompiler executable")
    parser.add_argument("--timeout", type=int, default=3600)
    args = parser.parse_args()
    report, out = None, None
    try:
        if args.timeout <= 0:
            raise ValueError("timeout must be positive")
        elf = args.elf.resolve(strict=True)
        projection = args.projection.resolve(strict=True)
        patched = (projection / "patched.elf").resolve(strict=True)
        recomp = (args.ee_recomp or run_game.native_executable(
            args.build_dir, "ee_recomp", args.config)).resolve(strict=True)
        game, receipt = authenticate_projection(elf, args.patch_dir, projection)
        initial = {name: shared_ir.digest(path) for name, path in
                   (("original", elf), ("projected", patched), ("recompiler", recomp))}
        sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR)
        key = comparison_key(receipt, initial["recompiler"], sources)
        # This is deliberately outside the canonical per-game EE cache.
        root = GENERATED_DIR / "patches"
        root.mkdir(parents=True, exist_ok=True)
        if root.is_symlink() or root.resolve() != root.absolute():
            raise ValueError("patch output root must not be redirected")
        game_root = root / game
        game_root.mkdir(exist_ok=True)
        if game_root.resolve() != game_root.absolute():
            raise ValueError("patch game directory must not be redirected")
        out = game_root / key[:24]
        if out.exists() or out.is_symlink():
            raise ValueError(f"comparison requires fresh output: {out}")
        if any(out == p or out in p.parents or p in out.parents
               for p in (elf, patched, recomp, projection, args.patch_dir.resolve())):
            raise ValueError("comparison output overlaps inputs")
        out.mkdir(exist_ok=False)
        report = {"schema": "ps2-patch-ir-comparison-v1", "complete": False,
                  "comparison_key": key, "projection": receipt, "input_hashes": initial,
                  "ir_sources": sources, "arms": {}, "runtime_executed": False}
        print(f"Patch IR comparison: {out}", flush=True)
        data = {}
        for label, image in (("original", elf), ("projected", patched)):
            meta, hashes, summary = discover(recomp, image, out / label, args.timeout)
            data[label] = meta, hashes
            report["arms"][label] = summary
        left, right = data["original"], data["projected"]
        report["delta"] = inventory_delta(left[1], right[1])
        addresses = [row["address"] for row in receipt["writes"]]
        report["owners"] = {label: owners(meta, addresses)
                            for label, (meta, _) in data.items()}
        report["uncovered_projected_writes"] = [
            address for address, names in report["owners"]["projected"].items() if not names]
        if (authenticate_projection(elf, args.patch_dir, projection) != (game, receipt) or
                initial != {name: shared_ir.digest(path) for name, path in
                            (("original", elf), ("projected", patched), ("recompiler", recomp))} or
                sources != run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR)):
            raise ValueError("comparison inputs changed")
        report["complete"] = True
        print("IR inventory delta: " + ", ".join(
            f"{name}={len(items)}" for name, items in report["delta"].items()))
        print("Uncovered projected writes: " + str(len(report["uncovered_projected_writes"])))
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        if report is not None:
            report["error"] = str(error)
        print(f"Patch IR comparison refused: {error}", file=sys.stderr)
        return 1
    finally:
        if report is not None:
            (out / "comparison.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
