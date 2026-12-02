#!/usr/bin/env python3
"""Strict synchronous comparison of matched static VU1 scalar readiness builds."""
import argparse
import json
import os
from pathlib import Path
import shutil
import sys
from types import SimpleNamespace

from replay_ee_dedup_experiment import (
    read_json, record_count, replay_environment, run_one, sha,
    validate_raster_library,
)
from replay_ee_graphics_sweep import validate_run
from replay_vu1_packaging import startup_profile
from build_vu1_aot import table_ir, table_object_identity


def inventory_identity(root, readiness):
    receipt_path = root / "vu1-static-receipt.json"
    receipt = read_json(receipt_path)
    if (receipt["scalar_readiness"] is not readiness or
            receipt["profile_mul_corrections"] is not False or
            receipt["interpreter_only"] or not receipt["matched_static_receipt_sha256"]):
        raise ValueError("expected uninstrumented, matched static readiness inventory")
    extension = ".obj" if os.name == "nt" else ".o"
    rows = receipt["programs"]
    names = [row["capture"] for row in rows]
    if not names or names != sorted(set(names)):
        raise ValueError("invalid static program inventory")
    objects = {"table" + extension: receipt["table_sha256"]}
    for index, row in enumerate(rows):
        name = f"program_{index}"
        if row["object"] != name + extension:
            raise ValueError("invalid static object name")
        ir = root / "ir" / (name + ".ll")
        source = ir.read_text(encoding="utf-8")
        if (sha(ir) != row["ir_sha256"] or
                source.count("call void @vu_q_sync(") != row["q_sync_sites"] or
                source.count("call void @vu_scalar_sync(") != row["p_sync_sites"]):
            raise ValueError("static IR receipt differs: " + name)
        objects[row["object"]] = row["object_sha256"]
    if any(sha(root / name) != digest for name, digest in objects.items()):
        raise ValueError("static object receipt differs")
    table_source = root / "ir" / "table.ll"
    if table_source.read_text(encoding="utf-8") != table_ir(len(rows), False, False):
        raise ValueError("static registration table IR differs")
    table_identity = table_object_identity(root / ("table" + extension))
    manifest = root / "vu1-objects.cmake"
    expected = ("set(EE_VU1_AOT_OBJECTS\n" +
                "\n".join('    "${CMAKE_CURRENT_LIST_DIR}/' + name + '"'
                          for name in objects) + "\n)\n")
    if manifest.read_text(encoding="utf-8") != expected:
        raise ValueError("static object manifest differs")
    return {"receipt_sha256": sha(receipt_path), "manifest_sha256": sha(manifest),
            "receipt": receipt, "table_ir_sha256": sha(table_source),
            "table_object_identity": table_identity,
            "object_bytes": sum((root / name).stat().st_size for name in objects)}


def compare_inventories(baseline, candidate):
    a, b = baseline["receipt"], candidate["receipt"]
    for key in ("compiler", "compiler_flags", "recompiler_sha256",
                "matched_static_receipt_sha256"):
        if a[key] != b[key]:
            raise ValueError("static builds differ: " + key)
    for key in ("table_ir_sha256", "table_object_identity"):
        if baseline[key] != candidate[key]:
            raise ValueError("static registration tables differ: " + key)
    keys = ("capture", "capture_sha256", "entry_pc", "object")
    if ([tuple(row[k] for k in keys) for row in a["programs"]] !=
            [tuple(row[k] for k in keys) for row in b["programs"]]):
        raise ValueError("static capture inventories differ")
    totals = {}
    for key in ("q_sync_sites", "p_sync_sites"):
        before = sum(row[key] for row in a["programs"])
        after = sum(row[key] for row in b["programs"])
        if any(x[key] < y[key] for x, y in zip(a["programs"], b["programs"])):
            raise ValueError("scalar sync site count increased")
        totals[key] = {"baseline": before, "candidate": after}
    if all(row["baseline"] == row["candidate"] for row in totals.values()):
        raise ValueError("no scalar sync sites eliminated")
    return totals


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("baseline-runner", "candidate-runner", "baseline", "candidate",
                 "elf", "disc", "profile", "recording", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--max-dispatches", type=int, default=40000000)
    parser.add_argument("--timeout-seconds", type=int, default=600)
    args = parser.parse_args()
    for key, value in vars(args).items():
        if isinstance(value, Path):
            setattr(args, key, value.resolve())
    try:
        if not 1 <= args.max_dispatches <= 0xffffffff or args.timeout_seconds < 1:
            raise ValueError("invalid dispatch/timeout budget")
        archive = Path(str(args.output) + ".zip")
        protected = (args.disc, args.elf, args.profile, args.recording,
                     args.baseline, args.candidate, args.baseline_runner, args.candidate_runner)
        if args.output.exists() or archive.exists() or any(
                out.is_relative_to(path) or path.is_relative_to(out)
                for out in (args.output, archive) for path in protected):
            raise ValueError("use a fresh output outside protected inputs")
        baseline = inventory_identity(args.baseline, False)
        candidate = inventory_identity(args.candidate, True)
        counts = compare_inventories(baseline, candidate)
        library, _, _ = validate_raster_library(args.profile, args.elf)
        polls = record_count(args.recording)
        env = replay_environment(Path(__file__).resolve().parents[1])
        env.update(PS2_VU1_AOT="static", PS2_VU1_REQUIRE_NATIVE="1",
                   PS2_VU1_ASYNC="0", PS2_GS_ASYNC="0",
                   PS2_RUNTIME_PROFILE="0", PS2_PROFILE_PCS="0",
                   PS2_REPORT_HOTSPOTS="0", PS2_REPORT_BOUNDARY_TIMING="0",
                   PS2_PROFILE_EE_PHASES="0", PS2_PROFILE_HORIZON="0",
                   PS2_VU1_WORKER_PROFILE="0", PS2_VU1_NATIVE_OVERLAP_PROFILE="0",
                   PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                   PS2_REPORT_CLOCK_STRIDE="1", PS2_TRACE_STRIDE_MASK="0",
                   PS2_SKIP_DISABLED_PROFILE_SCOPES="0",
                   PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT="0",
                   PS2_PAD0_REPLAY=str(args.recording))
        inputs = {"baseline_runner": args.baseline_runner, "candidate_runner": args.candidate_runner,
                  "elf": args.elf, "ee_image": library, "recording": args.recording}
        if env.get("PS2_MEMCARD"):
            inputs["memcard"] = Path(env["PS2_MEMCARD"])
        hashes = {key: sha(path) for key, path in inputs.items()}
        if hashes["baseline_runner"] == hashes["candidate_runner"]:
            raise ValueError("runner binaries are identical")
        result = {"schema": "vu1-scalar-readiness-sync-v1", "inputs": hashes,
                  "baseline_inventory": baseline, "candidate_inventory": candidate,
                  "sync_sites": counts, "recorded_polls": polls,
                  "max_dispatches": args.max_dispatches,
                  "environment": {k: v for k, v in sorted(env.items())
                                  if k.startswith("PS2_") and k != "PS2_MEMCARD"},
                  "runs": {}, "correctness_accepted": False, "error": None}
        args.output.mkdir(parents=True)
        reference = args.output / "baseline"
        try:
            programs = len(baseline["receipt"]["programs"])
            for arm, runner in (("baseline", args.baseline_runner),
                                ("control", args.baseline_runner),
                                ("candidate", args.candidate_runner)):
                print("VU1 scalar readiness:", arm, flush=True)
                directory = args.output / arm
                run = run_one(SimpleNamespace(**dict(vars(args), runner=runner)),
                              library, directory, env)
                result["runs"][arm] = run
                run.update(validate_run(args, directory, reference, args.recording, polls, run))
                report = read_json(directory / "report.json")
                if report["vu1_aot"]["programs"] != programs or report["vu1_worker"]["enabled"]:
                    raise ValueError("incorrect static/synchronous inventory: " + arm)
                run["startup"] = startup_profile(directory / "stderr.log", 0, programs)
            result["inputs_unchanged"] = (
                all(sha(path) == hashes[key] for key, path in inputs.items()) and
                inventory_identity(args.baseline, False) == baseline and
                inventory_identity(args.candidate, True) == candidate)
            if not result["inputs_unchanged"]:
                raise ValueError("comparison inputs changed")
            result["correctness_accepted"] = True
        except (KeyError, OSError, ValueError) as error:
            result["error"] = str(error)
        finally:
            (args.output / "comparison.json").write_text(
                json.dumps(result, indent=2) + "\n", encoding="utf-8")
            print("VU1 readiness archive:", shutil.make_archive(str(args.output), "zip", args.output))
        if not result["correctness_accepted"]:
            raise ValueError(result["error"])
    except (KeyError, OSError, ValueError) as error:
        print("VU1 readiness refused:", error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
