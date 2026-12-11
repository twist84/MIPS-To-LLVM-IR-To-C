"""Explicit missing-pair preparation using the existing authenticated tools."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import project_ps2_patches as projection_tool
import refresh_ps2_patch_ir as refresh
import publish_ps2_patch_cache as publication
import prepare_ps2_patch_runtime as runtime
import shared_ee_ir as ir
import run_game
from r5900_layout import game_directory, WORKSPACE_DIR


def require(condition, message):
    if not condition:
        raise ValueError(message)


def matching_generations(root):
    return [path for path in sorted(root.glob("matched-*"))
            if path.is_dir() and not path.is_symlink() and path.resolve() == path]


def existing_generation(elf, patches, projection, root, recomp, coverage, receipt):
    # Only complete, independently authenticated generations are reusable.
    for candidate in matching_generations(root):
        try:
            _, _, record = publication.validate_generation(
                elf, patches, projection, candidate, recomp, coverage, receipt)
            require(candidate.name == "matched-" + record["key"][:24],
                    "generation directory identity differs")
            return candidate
        except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError):
            continue
    return None


def compatible_control(root, inputs):
    for candidate in matching_generations(root):
        try:
            refresh.control_receipt(candidate, inputs)
            return candidate
        except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError):
            continue
    return None


def choose_recompiler(runner):
    for candidate in (runner.parent / "ee_recomp.exe",
                      WORKSPACE_DIR / "build" / "ee_recomp.exe",
                      WORKSPACE_DIR / "build" / "Release" / "ee_recomp.exe"):
        if candidate.is_file():
            return candidate.resolve(strict=True)
    raise ValueError("Build ee_recomp before preparing a new executable selection.")


def prepare_selection(root, elf, patches, catalogue, executable, runner):
    require(bool(executable), "no executable selection to prepare")
    recomp = choose_recompiler(runner)
    work = game_directory(elf) / "ee"
    coverage = (ir.ir_directory(work) / "ee_functions.json").resolve(strict=True)
    receipt = (work / "translation-cache.json").resolve(strict=True)
    refresh.coverage_reference(coverage, receipt, catalogue.identity)
    source = elf.read_bytes()
    report, image = projection_tool.projection_report(
        source, catalogue.patch, executable, normalize=True, project=True)
    require(report["original_elf"] == catalogue.identity and
            report["groups"] == executable and report["projectable"] is True,
            "selected executable projection differs")
    # Check timing/width/range constraints before any expensive compilation.
    runtime.plan_bytes(report)
    inputs = {"projection": report, "recompiler": ir.digest(recomp),
              "sources": run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp),
              "coverage_metadata": ir.digest(coverage), "coverage_receipt": ir.digest(receipt),
              "policy": {"cold": ["--jump-table-pilot"], "append": "default-batch-128-production-order"},
              "tooling": refresh.tooling_identity(True), "native": True, "sample": None,
              "opt": 5, "native_target": refresh.native_identity(5), "jobs": 6, "max_entries": 1024}
    with tempfile.TemporaryDirectory(prefix="ps2-gui-projection-") as temp:
        projection = Path(temp).resolve()
        (projection / "patched.elf").write_bytes(image)
        (projection / "projection.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        generation = existing_generation(elf, patches, projection, root, recomp, coverage, receipt)
        if generation is None:
            control = compatible_control(root, inputs)
            command = [sys.executable, str(Path(refresh.__file__)), str(elf),
                       "--projection", str(projection), "--patch-dir", str(patches),
                       "--ee-recomp", str(recomp), "--coverage-metadata", str(coverage),
                       "--coverage-receipt", str(receipt), "--native", "--opt", "5",
                       "--jobs", str(inputs["jobs"]), "--max-entries", str(inputs["max_entries"])]
            if control is not None:
                previous, digest = refresh.control_receipt(control, inputs)
                inputs["control"] = {"key": previous["key"], "receipt_sha256": digest}
                command.extend(("--reuse-control", str(control)))
            key = refresh.digest_json(inputs)
            generation = root / ("matched-" + key[:24])
            # An incomplete or conflicting directory must be reviewed, not overwritten.
            require(not generation.exists(), "matching generation directory is incomplete or incompatible")
            print("Preparing matched generation:", generation, flush=True)
            subprocess.run(command, check=True)
        else:
            print("Reusing authenticated matched generation:", generation, flush=True)
        publication.validate_generation(elf, patches, projection, generation, recomp, coverage, receipt)
        bundle = publication.publish(elf, patches, projection, generation, recomp, coverage, receipt)
        pair = runtime.prepare(elf, patches, bundle, generation, recomp, coverage, receipt)
        runtime.validate_pair(pair, elf, patches, runtime=True)
    return pair, generation
