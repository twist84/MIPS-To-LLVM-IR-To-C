#!/usr/bin/env python3
"""Matched authenticated patched-control replay; never reuse unpatched traces.

Tests runtime policy compatibility, not the P40 host/guest compiler build.
All arms use the same original/projected libraries and deterministic inputs.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import zipfile

import launch_ps2_data_patch as launch
from ee_fastmem_evidence import fastmem_environment
from replay_ee_graphics_profile import normalize
from replay_ee_graphics_sweep import report_differences
from run_gameplay_throughput import recording_script

# Each independent optimization is tested against the direct-dispatch
# patched control; the indirect arm verifies the direct-dispatch baseline.
# Repeat control last to distinguish drift from candidate differences.
ARMS = (
    ("control", (1, 0, 0, 0, 0)),
    ("indirect", (0, 0, 0, 0, 0)),
    ("successors", (1, 1, 0, 0, 0)),
    ("event-budget", (1, 0, 1, 0, 0)),
    ("idle", (1, 0, 0, 1, 0)),
    ("horizon", (1, 0, 0, 0, 1)),
    ("combined", (1, 1, 1, 1, 1)),
    ("control-repeat", (1, 0, 0, 0, 0)),
)
IDLE_CONFIRMATION_ARMS = (
    ("control", (1, 0, 0, 0, 0)),
    ("idle", (1, 0, 0, 1, 0)),
    ("idle-repeat", (1, 0, 0, 1, 0)),
    ("control-repeat", (1, 0, 0, 0, 0)),
)
FLAGS = ("PS2_EE_DIRECT_DISPATCH", "PS2_EE_SUCCESSOR_LINKS", "PS2_EE_REUSE_EVENT_BUDGET",
         "PS2_IDLE_SKIP", "PS2_PROFILE_HORIZON")


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def replay_environment(card, pad, rtc):
    # Do not inherit loose PS2/GS settings from the interactive launcher.
    # This is the runtime subset of the P40 deterministic observation policy,
    # with the optimization axes above controlled independently.
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("PS2_", "EE_WEBGPU_")) and key != "LLVM_PROFILE_FILE"}
    env.update(PS2_MEMCARD=str(card), PS2_PAD0_SCRIPT=pad, PS2_RTC_FIXED_UTC=str(rtc),
               PS2_VU1_AOT="static", PS2_VU1_REQUIRE_NATIVE="1",
               PS2_VU1_ASYNC="1", PS2_GS_ASYNC="1", PS2_GS_GPU_VRAM="1",
               PS2_VU1_JOIN_AT_FIELD="1", PS2_VU1_BACKGROUND_POLL_STRIDE="1",
               PS2_VU1_DETERMINISTIC_JOIN="0", PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="1",
               PS2_VIF1_DETERMINISTIC_BATCH="1", PS2_VIF1_BATCH_VU1_LAUNCHES="1",
               PS2_VIF1_BATCH_VU1_LIMIT="32", PS2_VIF1_BATCH_VU1_PROBE="0",
               PS2_VIF1_PREPARE_NARROW_UNPACK="0", PS2_VIF1_REUSE_STAGED_CODE="0",
               PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT="0", PS2_VIF1_JOIN_PROFILE="0",
               PS2_VIF1_LAUNCH_SUFFIX_PROFILE="0", PS2_HOST_CORE_PLACEMENT="unrestricted",
               PS2_HOST_AUDIO="0", PS2_SPEED_PERCENT="0", PS2_GS_PACKED_DIRECT="1",
               PS2_RUNTIME_PROFILE="0", PS2_REPORT_CLOCK_STRIDE="256",
               PS2_REPORT_HOTSPOTS="0", PS2_REPORT_BOUNDARY_TIMING="0",
               PS2_PROFILE_PCS="0", PS2_PROFILE_EE_PHASES="0",
               PS2_SKIP_DISABLED_PROFILE_SCOPES="1", PS2_P5Q_PRESENT_PROGRESS="1",
               PS2_VU1_MEMO_SHADOW="0", PS2_VU1_WORKER_PROFILE="0",
               PS2_VU1_NATIVE_OVERLAP_PROFILE="0", PS2_TRACE_BUFFERED="1",
               PS2_REPORT_SNAPSHOT_MS="2000", PS2_REPORT_PROGRESS_EVERY="8192",
               PS2_DISPATCH_TRACE_EVERY="1024", PS2_WINDOW_PUMP_STRIDE="64",
               PS2_NATIVE_ALU_CERTIFICATES="0", PS2_GIF_IMAGE_DIGEST="0",
               PS2_SCALE="1", EE_WEBGPU_ASPECT="16:9")
    env.update(fastmem_environment("baseline"))
    return env


def policy_env(env, policy):
    return dict(env, **dict(zip(FLAGS, map(str, policy), strict=True)))


def trace_identity(path):
    count = 0
    sha = hashlib.sha256()
    with path.open("rb") as stream:
        for line in stream:
            if line.startswith(b"dispatch="):
                sha.update(line.rstrip(b"\r\n") + b"\n")
                count += 1
    if not count:
        raise ValueError("empty sampled dispatch trace")
    return {"samples": count, "sha256": sha.hexdigest()}


def patch_evidence(stdout, report, receipt, policy):
    lines = stdout.splitlines()
    fields = report["gs_fields_started"]
    markers = (
        f"EE patch VSync optimization policy: idle_skip={policy[3]} horizon={policy[4]}",
        f"EE successor links: {policy[1]}",
        f"EE event budget offset reuse: {policy[2]}",
        f"EE patch VSync summary: active=1 fields={fields} words={receipt['executable_words']}",
        f"EE data patch VSync summary: fields={fields} writes={receipt['writes']}",
        "VU1 deterministic observation join: 1",
        "VIF1 deterministic batch: 1",
        "VIF1 batch VU1 limit: 32",
    )
    if not fields or any(marker not in lines for marker in markers):
        raise ValueError("requested optimization, patch or field evidence missing")
    direct = [line for line in lines if line.startswith("EE direct dispatch: enabled (")]
    if len(direct) != policy[0]:
        raise ValueError("requested direct dispatch policy not confirmed")
    if not any(line.startswith("GS async: enabled") for line in lines):
        raise ValueError("asynchronous GS not confirmed")
    code = [line for line in lines if line.startswith("EE patch VSync: activated at ")]
    data = [line for line in lines if line.startswith("EE data patch VSync: activated at ")]
    if len(code) != 1 or len(data) != 1 or code[0].split(" at ", 1)[1] != data[0].split(" at ", 1)[1]:
        raise ValueError("combined activation not simultaneous and unique")
    worker, aot = report["vu1_worker"], report["vu1_aot"]
    if (worker["enabled"] is not True or not worker["collected_jobs"] or worker["host_failures"] or
            worker["rejected_jobs"] or not aot["native_pairs"] or aot["interpreter_fallbacks"] or
            report["m2_vif1_producer"]["vu_start_rejections"] or report["timing_observer_failed"] or
            report["m2_iop_guest_fault"]):
        raise ValueError("native execution, device or worker failure")
    return {"activation": code[0].split(" at ", 1)[1], "fields": fields,
            "native_pairs": aot["native_pairs"]}


def compare(reference, candidate):
    differences = list(report_differences(candidate["report"], reference["report"]))
    return {"equivalent": not differences and candidate["trace"] == reference["trace"] and
            candidate["image"] == reference["image"] and candidate["patch"] == reference["patch"],
            "report_differences": differences[:100], "report_difference_count": len(differences),
            "trace_match": candidate["trace"] == reference["trace"],
            "image_match": candidate["image"] == reference["image"],
            "patch_match": candidate["patch"] == reference["patch"]}


def run_arm(args, folder, plan, receipt, env, policy, *, experimental_libraries=None):
    folder.mkdir()
    command = launch.command_for(args.runner, args.pair, plan, args.disc_folder,
                                 args.window, args.max_dispatches, combined=True)
    if experimental_libraries is not None:
        # Internal experiment hook only. The ordinary launch path never
        # substitutes DLLs; the guest PGO audit owns and validates these.
        original, projected = experimental_libraries
        command[2] = str(original)
        index = next(i for i, item in enumerate(command) if item.startswith("--patch-vsync-library="))
        command[index] = "--patch-vsync-library=" + str(projected)
    command += ["--ee-clock=reference-compat", "--trace",
                f"--report={folder / 'report.json'}",
                f"--gs-webgpu-snapshot={folder / 'gs-webgpu.ppm'}"]
    row = {"command": command, "policy": dict(zip(FLAGS, policy)), "error": None}
    start = time.monotonic()
    try:
        with (folder / "stdout.log").open("wb") as out, (folder / "stderr.log").open("wb") as err:
            result = subprocess.run(command, env=policy_env(env, policy), stdout=out, stderr=err,
                                    timeout=args.timeout_seconds, check=False)
        row["returncode"] = result.returncode
    except subprocess.TimeoutExpired:
        row["returncode"] = None
        row["error"] = "timeout"
    row["wall_seconds"] = time.monotonic() - start
    try:
        if row["returncode"] != 4:
            raise ValueError(f"runner exit {row['returncode']} (expected dispatch-budget stop 4)")
        report_path = folder / "report.json"
        report = json.loads(report_path.read_text(encoding="utf-8"))
        if report["snapshot_kind"] != "stopped" or report["dispatches"] != args.max_dispatches:
            raise ValueError("terminal dispatch budget not reached")
        stdout = (folder / "stdout.log").read_text(encoding="utf-8", errors="replace")
        stderr = (folder / "stderr.log").read_text(encoding="utf-8", errors="replace")
        if "GS async worker failed" in stderr:
            raise ValueError("GS worker failed")
        if args.window and not report["m2_gs_presentation"]["window_present_succeeded"]:
            raise ValueError("requested window presentation failed")
        if "GS native WebGPU raster readback:" not in stdout:
            raise ValueError("actual GPU snapshot unavailable")
        evidence = {"report": normalize(report), "trace": trace_identity(folder / "stdout.log"),
                    "image": digest(folder / "gs-webgpu.ppm"),
                    "patch": patch_evidence(stdout, report, receipt, policy)}
        idle = re.findall(r"EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)", stderr)
        row.update(report_sha256=digest(report_path), trace=evidence["trace"],
                   image_sha256=evidence["image"], patch=evidence["patch"],
                   idle_skip=[int(x) for x in idle[0]] if len(idle) == 1 else None,
                   fields_per_wall_second=evidence["patch"]["fields"] / row["wall_seconds"])
        if policy[3] and row["idle_skip"] is None:
            raise ValueError("requested idle-skip summary missing")
        return row, evidence
    except (OSError, ValueError, KeyError, TypeError) as error:
        row["error"] = str(error)
        return row, None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for name in ("pair", "pair-patch-dir", "generation", "data-patch-dir", "runner",
                 "disc-folder", "memcard", "recording", "out"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--rtc", type=int, required=True)
    parser.add_argument("--max-dispatches", type=int, default=40000000)
    parser.add_argument("--timeout-seconds", type=int, default=600)
    parser.add_argument("--matrix", choices=("screen", "idle-confirmation"), default="screen",
                        help="Full screening or focused repeated patched idle comparison")
    parser.add_argument("--window", action="store_true", help="Also measure actual window presentation")
    args = parser.parse_args()
    summary = {"schema": "ps2-patched-optimization-replay-v1", "runs": [],
               "performance_accepted": False, "error": None}
    archive = None
    created = False
    try:
        for name in ("elf", "pair", "pair_patch_dir", "generation", "data_patch_dir", "runner",
                     "disc_folder", "memcard", "recording"):
            setattr(args, name, getattr(args, name).resolve(strict=True))
        args.out = args.out.resolve()
        if not 1 <= args.max_dispatches <= 4294967295 or args.timeout_seconds < 1:
            raise ValueError("invalid execution limit")
        if not args.disc_folder.is_dir() or not args.runner.is_file() or args.memcard.stat().st_size != 8650752:
            raise ValueError("runner, disc directory and raw 8 MiB PS2 memory card required")
        archive = Path(str(args.out) + ".zip")
        if archive.exists() or archive.is_symlink():
            raise ValueError("archive already exists")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        auth_args = (args.elf, args.pair, args.pair_patch_dir, args.generation,
                     args.data_patch_dir, args.group, args.runner, True)
        plan, receipt = launch.authenticate(*auth_args)
        plan_path = args.out / "data-vsync.txt"
        plan_path.write_bytes(plan)
        fixed = {"memcard": digest(args.memcard), "recording": digest(args.recording)}
        dependencies = {p.name: digest(p) for p in sorted(args.runner.parent.glob("*.dll"))}
        pad = recording_script(args.recording.read_text(encoding="utf-8", errors="replace"))
        env = replay_environment(args.memcard, pad, args.rtc)
        summary.update(authentication=receipt, inputs=fixed, runner_dependencies=dependencies,
                       environment={k: v for k, v in env.items() if k.startswith(("PS2_", "EE_WEBGPU_"))},
                       max_dispatches=args.max_dispatches, window=args.window, matrix=args.matrix,
                       disc_folder=str(args.disc_folder), disc_contents_hashed=False)

        def check_inputs():
            if (launch.authenticate(*auth_args) != (plan, receipt) or plan_path.read_bytes() != plan or
                    fixed != {"memcard": digest(args.memcard), "recording": digest(args.recording)} or
                    dependencies != {p.name: digest(p) for p in sorted(args.runner.parent.glob("*.dll"))}):
                raise ValueError("authenticated replay inputs changed")

        reference = None
        for name, policy in (ARMS if args.matrix == "screen" else IDLE_CONFIRMATION_ARMS):
            check_inputs()
            print("Patched optimization replay:", name, flush=True)
            row, evidence = run_arm(args, args.out / name, plan_path, receipt, env, policy)
            row["name"] = name
            summary["runs"].append(row)
            if name == "control":
                if evidence is None:
                    raise ValueError("patched control failed: " + str(row["error"]))
                reference = evidence
            if evidence is not None:
                row["comparison"] = compare(reference, evidence)
            else:
                row["comparison"] = {"equivalent": False}
            (args.out / "optimization-replay.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
        check_inputs()
        summary["observed_equivalence"] = all(row["comparison"]["equivalent"] for row in summary["runs"])
        # This screening run does not establish repeatable P40 performance.
        # A subsequent rotated matched A/A/B experiment is required.
        if not summary["observed_equivalence"]:
            summary["error"] = "one or more patched optimization arms diverged"
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        summary["error"] = str(error)
    finally:
        if created:
            (args.out / "optimization-replay.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
            with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=3) as output:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file():
                        output.write(path, path.relative_to(args.out))
            print("Replay archive:", archive, flush=True)
    if summary["error"]:
        print("Patched replay refused:", summary["error"], file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
