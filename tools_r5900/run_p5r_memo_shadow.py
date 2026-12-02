#!/usr/bin/env python3
"""P5r: observe VU1 result reuse without ever bypassing native execution."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import zipfile

from replay_ee_dedup_experiment import (
    late_execution_window, read_json, record_count, replay_environment,
    replay_summary, run_one, sha, terminal_budget, trace_comparison,
    validate_raster_library,
)
from replay_ee_graphics_profile import normalize
from vu1_register_pilot import host_configuration, receipt, save_runner


def architectural_report(report):
    result = normalize(report)
    for program in result["vu1_aot"]["program_profiles"]:
        program.pop("memo_shadow", None)
    return result


def trace_identity(path):
    rows = re.findall(rb"(?m)^dispatch=\d+ pc=0x[0-9a-fA-F]+ -> 0x[0-9a-fA-F]+ "
                      rb"reason=\w+\(\d+\) status=\d+[^\r\n]*", path.read_bytes())
    if not rows:
        raise ValueError("missing sampled dispatch transitions")
    return {"samples": len(rows), "sha256": hashlib.sha256(b"\n".join(rows)).hexdigest()}


def check_run(folder, run, polls, limit, asynchronous, shadow, targets):
    pad = replay_summary(folder / "stderr.log")
    if (run["returncode"] != 4 or not terminal_budget(folder, limit) or
            pad != {"consumed": polls, "total": polls, "valid": True}):
        raise ValueError("strict terminal/PAD gate failed: " + str(folder) + " " + str(pad))
    report = read_json(folder / "report.json")
    aot, worker = report["vu1_aot"], report["vu1_worker"]
    if (not aot["native_pairs"] or aot["interpreter_fallbacks"] or
            worker["enabled"] is not asynchronous or
            (asynchronous and not worker["collected_jobs"]) or
            report["timing_observer_failed"] or report["m2_iop_guest_fault"]):
        raise ValueError("native/timing gate failed: " + str(folder))
    profiles = [{"pc": p["pc"], "code_fnv1a64": p["code_fnv1a64"],
                 **p["memo_shadow"]} for p in aot["program_profiles"]
                if "memo_shadow" in p]
    if shadow:
        if {(p["pc"], p["code_fnv1a64"]) for p in profiles} != targets:
            raise ValueError("hot VU1 identities not both observed")
        for p in profiles:
            if (p["rejected"] or not p["full"]["attempts"] or
                    not p["full"]["native_exclusive_ns"] or p["full"]["mismatches"] or
                    p["full"]["attempts"] != p["data_only"]["attempts"]):
                raise ValueError("shadow full-state consistency/profile gate failed")
    elif profiles:
        raise ValueError("shadow enabled in a control")
    return {
        "pad": pad,
        "image_sha256": sha(folder / "gs-webgpu.ppm"),
        "trace": trace_identity(folder / "stdout.log"),
        "report_digest": hashlib.sha256(json.dumps(architectural_report(report),
            sort_keys=True, separators=(",", ":")).encode()).hexdigest(),
        "late": late_execution_window(folder / "stderr.log", limit, require_presents=True),
        "memo_profiles": profiles,
        "native_profiles": [p for p in aot["program_profiles"]
                            if (p["pc"], p["code_fnv1a64"]) in targets],
    }


def run_phase(a, library, runner, env, name, recording):
    directory = a.out / name
    directory.mkdir()
    asynchronous = name == "async"
    phase = {"recording": str(recording), "recording_sha256": sha(recording),
             "runs": {}, "error": None, "admitted": False}
    polls = record_count(recording)
    env = dict(env, PS2_VU1_ASYNC=str(int(asynchronous)), PS2_GS_ASYNC=str(int(asynchronous)),
               PS2_PAD0_REPLAY=str(recording), PS2_VU1_WORKER_PROFILE=str(int(asynchronous)))
    args = argparse.Namespace(runner=runner, elf=a.elf, disc=a.disc,
                              max_dispatches=a.max_dispatches, timeout_seconds=600)
    try:
        for arm in ("baseline", "control", "shadow"):
            print(f"P5r {name}: {arm}", flush=True)
            folder = directory / arm
            row = run_one(args, library, folder, dict(env, PS2_VU1_MEMO_SHADOW=str(int(arm == "shadow"))))
            phase["runs"][arm] = row
            row.update(check_run(folder, row, polls, a.max_dispatches, asynchronous,
                                 arm == "shadow", a.targets))
            if arm != "baseline":
                base = phase["runs"]["baseline"]
                trace = trace_comparison(directory / "baseline" / "stdout.log", folder / "stdout.log")
                row["trace_comparison"] = trace
                if (not trace["common_samples"] or trace["different_common_samples"] or
                        trace["unpaired_samples"] or any(row[k] != base[k] for k in
                        ("image_sha256", "trace", "report_digest", "pad"))):
                    raise ValueError("strict A/A or shadow comparison failed: " + arm)
        if sha(recording) != phase["recording_sha256"]:
            raise ValueError("PAD input changed")
        phase["admitted"] = True
    except (OSError, ValueError, KeyError) as error:
        phase["error"] = str(error)
    return phase


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("profile", "elf", "disc", "recording", "out"):
        p.add_argument("--" + key, required=True, type=Path)
    p.add_argument("--build-dir", type=Path, default=Path("build"))
    p.add_argument("--async-recording", type=Path,
                   help="independently captured complete async PAD recording; default uses sync recording")
    p.add_argument("--sync-only", action="store_true")
    p.add_argument("--targets", nargs=2, default=("0730:80e18246ed4922d9", "0620:a915d89f3ba0632f"),
                   help="two PC:code_fnv1a64 identities; defaults are the P5q late-window hotspots")
    p.add_argument("--jobs", type=int, default=8)
    p.add_argument("--max-dispatches", type=int, default=40000000)
    a = p.parse_args()
    for key, value in vars(a).items():
        if isinstance(value, Path):
            setattr(a, key, value.resolve())
    if (os.name != "nt" or not 1 <= a.jobs <= 16 or
            not 27500000 < a.max_dispatches <= 0xffffffff):
        p.error("Windows native O5, 1–16 jobs and a complete late dispatch window required")
    if a.out.exists() or a.out.with_suffix(".zip").exists() or any(
            a.out.is_relative_to(path) or path.is_relative_to(a.out)
            for path in (a.profile, a.disc, a.build_dir, a.recording)):
        p.error("fresh isolated output required")
    if (any(not re.fullmatch(r"[0-9a-fA-F]{4}:[0-9a-fA-F]{16}", target) for target in a.targets) or
            len(set(target.lower() for target in a.targets)) != 2):
        p.error("two distinct 4-digit PC:16-digit code identity pairs required")
    target_env = ",".join(target.lower() for target in a.targets)
    a.targets = {(int(target[:4], 16), target[5:].lower()) for target in a.targets}
    if any(pc >= 0x4000 or pc & 7 for pc, _ in a.targets):
        p.error("target PC must be aligned and within VU1 micro memory")
    root = Path(__file__).resolve().parents[1]
    a.out.mkdir(parents=True)
    summary = {"schema": "ee-p5r-memo-shadow-v1", "production_promotion": False,
               "phases": {}, "error": None}
    try:
        library, _, _ = validate_raster_library(a.profile, a.elf)
        config, control = host_configuration(root, a.build_dir, a.out / "host-build")
        if a.out.is_relative_to(control.parent) or control.is_relative_to(a.out):
            raise ValueError("output overlaps static VU1 inventory")
        inventory = receipt(control)
        if inventory["register_pilots"] or inventory["interpreter_only"]:
            raise ValueError("unmodified native static VU1 control required")
        env = replay_environment(root)
        env.update(PS2_VU1_AOT="static", PS2_VU1_REQUIRE_NATIVE="1",
                   PS2_RUNTIME_PROFILE="1", PS2_PROFILE_EE_PHASES="0",
                   PS2_REPORT_CLOCK_STRIDE="256", PS2_SKIP_DISABLED_PROFILE_SCOPES="1",
                   PS2_EE_REUSE_EVENT_BUDGET="0", PS2_EE_SUCCESSOR_LINKS="0",
                   PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_FAST_QUIET_TURNS="0",
                   PS2_IOP_COALESCE_IDLE_TURNS="0", PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0",
                   PS2_P5Q_PRESENT_PROGRESS="1", PS2_VU1_MEMO_SHADOW="0",
                   PS2_VU1_MEMO_TARGETS=target_env,
                   PS2_VU1_NATIVE_OVERLAP_PROFILE="0")
        env.pop("PS2_VU1_WORKER_PROFILE_WINDOW", None)
        for key in ("PS2_PROFILE_PCS", "PS2_PROFILE_HORIZON", "PS2_REPORT_HOTSPOTS",
                    "PS2_REPORT_BOUNDARY_TIMING", "PS2_PROFILE_IOP_SERVICE", "PS2_PROFILE_IOP_KERNEL"):
            env[key] = "0"
        files = {"elf": a.elf, "dll": library, "static_receipt": control,
                 "static_manifest": control.parent / "vu1-objects.cmake", "recording": a.recording}
        if a.async_recording:
            files["async_recording"] = a.async_recording
        if env.get("PS2_MEMCARD"):
            files["memcard"] = Path(env["PS2_MEMCARD"])
        if "memcard" not in files or not files["memcard"].is_file():
            raise ValueError("set PS2_MEMCARD to the existing reference memory card")
        summary["inputs"] = {key: sha(path) for key, path in files.items()}
        summary["static_programs"] = len(inventory["programs"])
        summary["targets"] = target_env
        summary["environment"] = {k: v for k, v in env.items() if k.startswith("PS2_")}
        for name, command in (
                ("configure", [*config, "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(files["static_manifest"])]),
                ("build", ["cmake", "--build", a.out / "host-build", "--config", "Release",
                           "--target", "ee_game_runner", "--parallel", a.jobs])):
            print("P5r", name, flush=True)
            with (a.out / (name + ".log")).open("wb") as log:
                if subprocess.run(list(map(str, command)), env=env, stdout=log,
                                  stderr=subprocess.STDOUT, check=False).returncode:
                    raise ValueError("isolated runner " + name + " failed")
        runner = save_runner(a.out / "host-build", a.out / "runner-control")
        files["runner"] = runner
        summary["inputs"]["runner"] = sha(runner)
        summary["phases"]["sync"] = run_phase(a, library, runner, env, "sync", a.recording)
        if not a.sync_only:
            summary["phases"]["async"] = run_phase(a, library, runner, env, "async",
                                                   a.async_recording or a.recording)
        if {key: sha(path) for key, path in files.items()} != summary["inputs"]:
            raise ValueError("authenticated inputs changed")
        if receipt(control) != inventory:
            raise ValueError("static object or IR inventory changed")
    except (OSError, ValueError, KeyError) as error:
        summary["error"] = str(error)
    result = a.out / "p5r-memo-shadow.json"
    result.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    archive = a.out.with_suffix(".zip")
    with zipfile.ZipFile(archive, "x", zipfile.ZIP_DEFLATED) as z:
        for path in (result, a.out / "configure.log", a.out / "build.log"):
            if path.is_file():
                z.write(path, path.name)
        for phase in ("sync", "async"):
            for path in sorted((a.out / phase).rglob("*")):
                if path.is_file():
                    z.write(path, path.relative_to(a.out).as_posix())
    print("P5r shadow archive:", archive, flush=True)
    return int(bool(summary["error"]) or not summary["phases"] or
               any(not phase["admitted"] for phase in summary["phases"].values()))


if __name__ == "__main__":
    raise SystemExit(main())
