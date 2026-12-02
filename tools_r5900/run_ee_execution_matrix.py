#!/usr/bin/env python3
"""Build and replay independent P5n EE experiments, then their combination."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import zipfile

from ee_execution_pilot import MODES

ARMS = ("residency", "state-memory", "block-chain", "event-budget", "execution-combined")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("selection", "ir", "profile", "runner", "elf", "disc", "recording", "out"):
        p.add_argument("--" + key, required=True, type=Path)
    p.add_argument("--jobs", type=int, default=8)
    p.add_argument("--repeats", type=int, choices=(1, 2, 3), default=2)
    p.add_argument("--max-dispatches", type=int, default=40000000)
    p.add_argument("--modes", nargs="+", choices=ARMS, default=ARMS)
    a = p.parse_args()
    for key, value in vars(a).items():
        if isinstance(value, Path):
            setattr(a, key, value.resolve())
    if a.out.exists() or a.out.with_suffix(".zip").exists() or any(
            a.out.is_relative_to(path) for path in (a.profile, a.ir.parent, a.disc)):
        p.error("fresh matrix output outside active cache/disc required")
    if not 1 <= a.jobs <= 16:
        p.error("jobs must be 1–16")
    if not 1 <= a.max_dispatches <= 0xffffffff:
        p.error("invalid dispatch budget")
    root = Path(__file__).resolve().parent
    env = os.environ.copy()
    env.update(PS2_NATIVE_ALU_CERTIFICATES="0", PS2_VU1_AOT="static",
               PS2_VU1_REQUIRE_NATIVE="1", PS2_REPORT_CLOCK_STRIDE="256",
               PS2_SKIP_DISABLED_PROFILE_SCOPES="1", PS2_EE_REUSE_EVENT_BUDGET="0",
               PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_FAST_QUIET_TURNS="0",
               PS2_IOP_COALESCE_IDLE_TURNS="0", PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0")
    for key in ("PS2_RUNTIME_PROFILE", "PS2_PROFILE_EE_PHASES", "PS2_PROFILE_PCS",
                "PS2_PROFILE_HORIZON", "PS2_REPORT_HOTSPOTS", "PS2_REPORT_BOUNDARY_TIMING",
                "PS2_VU1_WORKER_PROFILE", "PS2_VU1_NATIVE_OVERLAP_PROFILE",
                "PS2_PROFILE_IOP_SERVICE", "PS2_PROFILE_IOP_KERNEL"):
        env[key] = "0"
    a.out.mkdir(parents=True)
    rows = {}
    attachments = []
    def run(script, args, log):
        print(f"Running {log.name}", flush=True)
        with log.open("wb") as stream:
            result = subprocess.run([sys.executable, str(root / script), *map(str, args)],
                                    env=env, stdout=stream, stderr=subprocess.STDOUT)
        attachments.append(log)
        return result.returncode
    # Build all selected IR arms before runtime measurement. Replay runs
    # are deliberately serial: simultaneous games corrupt the timing control.
    for mode in ARMS:
        if mode not in a.modes:
            continue
        row = rows[mode] = {"build": None, "runs": [], "error": None}
        if mode not in MODES:
            row["build"] = 0
            continue
        out = a.out / ("build-" + mode)
        row["build"] = run("build_ee_fmac_inline_experiment.py",
                           [a.selection, "--ir", a.ir, "--profile", a.profile,
                            "--out", out, "--mode", mode, "--jobs", a.jobs],
                           a.out / (mode + "-build.log"))
        plan = out / "helper-plan.json"
        if plan.is_file():
            attachments.append(plan)
        if row["build"]:
            row["error"] = "build refused; inspect log"
    for mode in ARMS:
        if mode not in rows:
            continue
        row = rows[mode]
        if row["error"]:
            continue
        # A combined correctness run must not obscure an independently
        # observed failure; a standalone combined rerun is allowed.
        if mode == "execution-combined" and any(
                rows[m]["error"] for m in ARMS[:-1] if m in rows):
            row["error"] = "combined replay withheld after independent failure"
            continue
        for repeat in range(1, a.repeats + 1):
            name = mode + "-r" + str(repeat)
            target = a.out / name
            variant = (["--event-budget-only"] if mode == "event-budget" else
                       ["--experiment", a.out / ("build-" + mode)])
            if mode == "execution-combined":
                variant.append("--with-event-budget-reuse")
            code = run("replay_ee_dedup_experiment.py",
                       ["--runner", a.runner, "--elf", a.elf, "--disc", a.disc,
                        "--profile", a.profile, "--recording", a.recording,
                        "--output", target, "--max-dispatches", a.max_dispatches,
                        "--control", "--sync", "--execution-check", *variant],
                       a.out / (name + ".log"))
            archive = target.with_suffix(".zip")
            if archive.is_file():
                attachments.append(archive)
            receipt = target / "comparison.json"
            trial = {"returncode": code}
            if receipt.is_file():
                data = json.loads(receipt.read_text(encoding="utf-8"))
                trial["inputs"] = data.get("inputs")
                trial["outputs"] = data.get("execution_outputs")
                trial["error"] = data.get("error")
                if all(data.get(k) for k in ("baseline", "control", "dedup")):
                    aa, ab, b = (data[k]["wall_seconds"] for k in ("baseline", "control", "dedup"))
                    mean = (aa + ab) / 2
                    trial.update(seconds=[aa, ab, b], aa_percent=abs(aa-ab)/mean*100,
                                 improvement_percent=(mean-b)/mean*100)
            row["runs"].append(trial)
            if code or not trial.get("outputs"):
                row["error"] = "replay correctness gate failed"
                break
        row["repeatable_gain"] = (not row["error"] and len(row["runs"]) >= 2 and all(
            r.get("improvement_percent", 0) > r.get("aa_percent", 0)
            for r in row["runs"]))
    # Each replay validates its own files. Also reject drift between arms.
    receipts = [r for row in rows.values() for r in row["runs"] if r.get("outputs")]
    identity = None
    matched = True
    for r in receipts:
        inputs, outputs = r["inputs"], r["outputs"]
        current = (inputs["runner_sha256"], inputs["elf_sha256"],
                   inputs["library_sha256"]["baseline"], inputs.get("recording_sha256"),
                   inputs.get("memcard_sha256"), outputs["report_sha256"],
                   outputs["image_sha256"])
        if identity is None:
            identity = current
        elif current != identity:
            matched = False
    summary = a.out / "matrix.json"
    summary.write_text(json.dumps({"schema": "ee-execution-matrix-v1",
        "cross_arm_identity_match": matched, "arms": rows}, indent=2) + "\n", encoding="utf-8")
    with zipfile.ZipFile(a.out.with_suffix(".zip"), "x", zipfile.ZIP_STORED) as z:
        z.write(summary, "matrix.json")
        for path in attachments:
            z.write(path, path.relative_to(a.out).as_posix())
    print("Matrix archive:", a.out.with_suffix(".zip"), flush=True)
    return int(not matched or any(row["error"] for row in rows.values()))


if __name__ == "__main__":
    sys.exit(main())
