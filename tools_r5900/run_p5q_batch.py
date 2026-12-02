#!/usr/bin/env python3
"""P5q orchestration; reuse the authenticated source matrix, never mutate active caches."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import zipfile

from replay_ee_dedup_experiment import (
    read_json, record_count, replay_environment, replay_summary, run_one, sha,
    terminal_budget, validate_raster_library,
)
from replay_ee_graphics_profile import extract_profile


def run_batch(a, tool):
    a.out.mkdir(parents=True)
    archives = []
    phases = {}
    common = ["--selection", a.selection, "--ir", a.ir, "--profile", a.profile,
              "--elf", a.elf, "--disc", a.disc, "--build-dir", a.build_dir,
              "--jobs", a.jobs, "--repeats", a.repeats,
              "--max-dispatches", a.max_dispatches, "--accounting-top", a.accounting_top]
    if a.vu1_capture:
        common += ["--vu1-capture", a.vu1_capture]
    def phase(name, flag, recording, modes):
        directory = a.out / name
        command = [sys.executable, tool / "run_ee_source_execution_matrix.py", *common,
                   flag, "--recording", recording, "--out", directory,
                   "--modes", *modes]
        result = subprocess.run(list(map(str, command)), check=False)
        summary = directory / "matrix.json"
        data = read_json(summary) if summary.is_file() else {}
        archive = directory.with_suffix(".zip")
        if archive.is_file():
            archives.append(archive)
        phases[name] = {"returncode": result.returncode, "modes": modes,
                        "cross_arm_identity_match": data.get("cross_arm_identity_match"),
                        "archive": archive.name if archive.is_file() else None}
        return directory, data

    _, sync = phase("sync", "--p5q-sync", a.recording,
                    ["source-accounting", "vu1-state-set", "vu1-mac-liveness"])
    winners = []
    if phases["sync"]["returncode"] == 0 and sync.get("cross_arm_identity_match"):
        winners = [mode for mode, row in sync["arms"].items()
                   if row.get("repeatable_gain")]
    recording = a.async_recording or a.recording
    asynchronous, _ = phase("async", "--p5q-async", recording,
                            ["vu1-ready-prune", "vu1-fixed-stalls", *winners])
    diagnostics = {"error": None}
    folder = a.out / "diagnostics"
    # Diagnostics use the control runner, not a candidate. Separate from
    # all performance timings, with the existing sampled phase collectors.
    try:
        comparison = read_json(asynchronous / "vu1-ready-prune-r1" / "comparison.json")
        runner = asynchronous / "runner-control" / "ee_game_runner.exe"
        baseline, _, hashes = validate_raster_library(a.profile, a.elf)
        if (sha(runner) != comparison["inputs"]["runner_sha256"] or
                hashes["baseline"] != comparison["inputs"]["library_sha256"]["baseline"]):
            raise ValueError("diagnostic control identity differs")
        env = replay_environment(tool.parent)
        env.update(comparison["environment"])
        env.update(PS2_RUNTIME_PROFILE="1", PS2_PROFILE_EE_PHASES="1",
                   PS2_VU1_WORKER_PROFILE="1", PS2_VU1_NATIVE_OVERLAP_PROFILE="1",
                   PS2_VU1_WORKER_PROFILE_WINDOW=f"27500000,{a.max_dispatches - 16384}",
                   PS2_PAD0_REPLAY=str(recording), PS2_P5Q_PRESENT_PROGRESS="1")
        expected_polls = record_count(recording)
        identity = {"runner": sha(runner), "elf": sha(a.elf), "dll": sha(baseline),
                    "recording": sha(recording)}
        if env.get("PS2_MEMCARD"):
            identity["memcard"] = sha(Path(env["PS2_MEMCARD"]))
        diagnostics["inputs"] = identity
        diagnostics["environment"] = {key: value for key, value in env.items()
                                      if key.startswith("PS2_")}
        args = argparse.Namespace(runner=runner, elf=a.elf, disc=a.disc,
                                  max_dispatches=a.max_dispatches, timeout_seconds=600)
        diagnostics["run"] = run_one(args, baseline, folder, env)
        if diagnostics["run"]["returncode"] != 4 or not terminal_budget(folder, a.max_dispatches):
            raise ValueError("diagnostic run did not reach dispatch limit")
        pad = replay_summary(folder / "stderr.log")
        diagnostics["pad_replay"] = pad
        if (not pad or not pad["valid"] or pad["consumed"] != expected_polls or
                pad["total"] != expected_polls):
            raise ValueError("diagnostic PAD replay differs")
        report = read_json(folder / "report.json")
        if (report["vu1_aot"]["interpreter_fallbacks"] or report["timing_observer_failed"] or
                report["m2_iop_guest_fault"] or not report["vu1_worker"]["enabled"]):
            raise ValueError("diagnostic native/timing gate failed")
        profile = extract_profile(report, folder / "stderr.log", True)
        prefix = "[vu1] worker profile snapshot dispatch="
        snapshots = []
        with (folder / "stderr.log").open(encoding="utf-8", errors="replace") as stream:
            for line in stream:
                if line.startswith(prefix):
                    head, payload = line[len(prefix):].split(" aot=", 1)
                    dispatch, fields = head.split(" fields=")
                    snapshots.append({"dispatch": int(dispatch), "fields": int(fields),
                                      "aot": json.loads(payload)})
        if len(snapshots) != 2:
            raise ValueError("missing late VU1 exclusive profile checkpoints")
        profile["vu1_window_snapshots"] = snapshots
        (folder / "profile.json").write_text(json.dumps(profile, indent=2) + "\n", encoding="utf-8")
        final = {"runner": sha(runner), "elf": sha(a.elf), "dll": sha(baseline),
                 "recording": sha(recording)}
        if "memcard" in identity:
            final["memcard"] = sha(Path(env["PS2_MEMCARD"]))
        if final != identity:
            raise ValueError("diagnostic input changed")
    except (OSError, ValueError, KeyError) as error:
        diagnostics["error"] = str(error)
    summary = {"schema": "ee-p5q-batch-v1", "phases": phases,
               "sync_winners_admitted_to_async": winners,
               "diagnostics": diagnostics, "production_promotion": False}
    receipt = a.out / "p5q-batch.json"
    receipt.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    archive = a.out.with_suffix(".zip")
    with zipfile.ZipFile(archive, "x", zipfile.ZIP_DEFLATED) as z:
        z.write(receipt, receipt.name)
        for path in archives:
            z.write(path, path.name, compress_type=zipfile.ZIP_STORED)
        if folder.is_dir():
            for path in sorted(folder.rglob("*")):
                if path.is_file():
                    z.write(path, path.relative_to(a.out).as_posix())
    print("P5q batch archive:", archive, flush=True)
    return int(any(row["returncode"] for row in phases.values()) or bool(diagnostics["error"]))
