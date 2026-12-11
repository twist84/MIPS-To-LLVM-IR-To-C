#!/usr/bin/env python3
"""Audit retained isolated patch IR, without rediscovery or runtime execution."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

from compare_ps2_patch_ir import (
    authenticate_projection, comparison_key, inventory_delta, owners)
from r5900_layout import GENERATED_DIR, RUNTIME_DIR, WORKSPACE_DIR
import run_game
import shared_ee_ir as shared_ir


def scan_modules(directory, metadata, addresses):
    """Instruction comments are positive evidence, not exhaustive CFG coverage."""
    wanted = {int(address, 0): address for address in addresses}
    pattern = re.compile(rb"(?m)^[ \t]*;[ \t]+0x([0-9a-fA-F]{1,8}):[ \t]+([^\r\n]+)")
    hashes = {}
    evidence = {address: {} for address in addresses}
    for function in metadata["functions"]:
        name = function["ir_path"]
        if Path(name).name != name or not name.endswith(".ll") or name in hashes:
            raise ValueError("unexpected or duplicate IR module")
        path = directory / name
        if path.is_symlink() or path.resolve(strict=True).parent != directory:
            raise ValueError("IR module outside its inventory")
        data = path.read_bytes()
        hashes[name] = hashlib.sha256(data).hexdigest()
        for match in pattern.finditer(data):
            address = wanted.get(int(match[1], 16))
            if address is not None:
                evidence[address].setdefault(name, []).append(match[2].decode("utf-8"))
    if set(hashes) != {path.name for path in directory.glob("*.ll")}:
        raise ValueError("unowned IR modules")
    return hashes, evidence


def inspect_comparison(directory, report):
    addresses = [row["address"] for row in report["projection"]["writes"]]
    hashes, result = {}, {}
    for arm in ("original", "projected"):
        ir = (directory / arm / "ir").resolve(strict=True)
        if ir != directory / arm / "ir":
            raise ValueError("redirected IR directory")
        marker = ir / "ee_functions.json"
        if shared_ir.digest(marker) != report["arms"][arm]["metadata_sha256"]:
            raise ValueError("metadata hash mismatch")
        meta = shared_ir.read_json(marker)
        hashes[arm], comments = scan_modules(ir, meta, addresses)
        if (len(hashes[arm]) != report["arms"][arm]["modules"] or
                len(hashes[arm]) != meta["function_count"]):
            raise ValueError("module count mismatch")
        result[arm] = {"block_entry_owners": owners(meta, addresses),
                       "instruction_comment_evidence": comments}
    delta = inventory_delta(hashes["original"], hashes["projected"])
    if delta != report["delta"]:
        raise ValueError("retained inventory delta differs from comparison")
    changed = sorted(delta["changed"] + delta["added"])
    result["unobserved_projected_instruction_comments"] = [
        address for address in addresses
        if not result["projected"]["instruction_comment_evidence"][address]]
    result["changed_or_added_projected_modules"] = {
        name: hashes["projected"][name] for name in changed}
    result["counts"] = {key: len(value) for key, value in delta.items()}
    return result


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
        game, receipt = authenticate_projection(elf, args.patch_dir, args.projection)
        report = shared_ir.read_json(directory / "comparison.json")
        key = comparison_key(receipt, report["input_hashes"]["recompiler"], report["ir_sources"])
        expected = GENERATED_DIR / "patches" / game / key[:24]
        if (directory != expected.resolve() or report["comparison_key"] != key or
                report["schema"] != "ps2-patch-ir-comparison-v1" or
                report["complete"] is not True or report["projection"] != receipt or
                report["runtime_executed"] is not False or
                report["ir_sources"] != run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)):
            raise ValueError("comparison provenance mismatch")
        output = directory / "instruction-audit.json"
        if output.exists() or output.is_symlink():
            raise ValueError("instruction audit already exists")
        evidence = inspect_comparison(directory, report)
        result = {"schema": "ps2-patch-instruction-audit-v1",
                  "comparison_key": key, "comparison_sha256": shared_ir.digest(directory / "comparison.json"),
                  "evidence": evidence, "runtime_executed": False,
                  "limitations": ["instruction comments provide positive evidence only",
                                  "old comparison did not retain per-module hashes; delta rechecked, not prior byte authentication",
                                  "no native object reuse or execution performed"]}
        with output.open("x", encoding="utf-8") as stream:
            json.dump(result, stream, indent=2)
            stream.write("\n")
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, KeyError, TypeError, RuntimeError) as error:
        parser.exit(1, f"Patch IR audit refused: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
