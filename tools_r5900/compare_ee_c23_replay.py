#!/usr/bin/env python3
"""Compare fixed-inventory EE execution using the same runtime and inputs."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

from replay_ee_dedup_experiment import sha, read_json, record_count, replay_summary, trace_comparison
from replay_ee_graphics_sweep import architectural_report, report_differences

TOOLS = Path(__file__).resolve().parent


def fingerprint(path):
    if path.is_symlink():
        raise ValueError(f"symlink input is not supported: {path}")
    if path.is_file():
        return {"kind": "file", "sha256": sha(path)}
    if not path.is_dir():
        raise ValueError(f"missing input: {path}")
    files = {}
    for item in sorted(path.rglob("*")):
        if item.is_symlink():
            raise ValueError(f"symlink input is not supported: {item}")
        if item.is_file():
            files[item.relative_to(path).as_posix()] = sha(item)
        elif not item.is_dir():
            raise ValueError(f"unsupported input: {item}")
    return {"kind": "directory", "files": files}


def checkpoints(path):
    with path.open(encoding="utf-8", errors="replace") as stream:
        return [line.rstrip() for line in stream
                if line.startswith(("EE state: dispatch=", "IOP checkpoint: dispatch="))]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for name in ("runner", "ee-recomp", "llvm-to-c", "disc", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--clang", required=True)
    parser.add_argument("--memcard", type=Path)
    parser.add_argument("--recording", type=Path)
    parser.add_argument("--iop-aot", type=Path)
    parser.add_argument("--vu1-aot", type=Path)
    parser.add_argument("--max-dispatches", type=int, default=10000)
    parser.add_argument("--timeout", type=int, default=600, help="timeout per execution arm (seconds)")
    parser.add_argument("--compile-timeout", type=int, default=3600,
                        help="timeout per discovery/emission/link stage (seconds)")
    parser.add_argument("--opt", type=int, choices=range(4), default=2)
    parser.add_argument("--jobs", type=int, choices=range(1, 33), default=2)
    parser.add_argument("--trace-every", type=int, default=1)
    parser.add_argument("--rtc", type=int, default=1167609600)
    parser.add_argument("--webgpu", action="store_true")
    args = parser.parse_args()
    report = None
    try:
        if sys.platform not in ("linux", "win32"):
            raise ValueError("fixed-inventory comparison currently supports Linux and Windows x64")
        if min(args.max_dispatches, args.timeout, args.trace_every, args.compile_timeout) <= 0:
            raise ValueError("limits must be positive")
        if (max(args.max_dispatches, args.trace_every) > 0xffffffff or
                (args.max_dispatches - 1) // args.trace_every >= 100000):
            raise ValueError("state trace exceeds runner limits; increase --trace-every (at most 100000 samples)")
        inputs = {}
        for key in ("elf", "runner", "ee_recomp", "llvm_to_c", "disc",
                    "memcard", "recording", "iop_aot", "vu1_aot"):
            value = getattr(args, key)
            if value is not None:
                if value.is_symlink():
                    raise ValueError(f"symlink input: {value}")
                inputs[key] = value.resolve(strict=True)
        compiler = shutil.which(args.clang)
        if not compiler:
            raise ValueError("Clang not found")
        inputs["clang"] = Path(compiler).resolve(strict=True)
        out = args.out.resolve()
        if args.out.is_symlink() or out.exists():
            raise ValueError("comparison requires fresh output")
        if any(out == p or out in p.parents or p in out.parents for p in inputs.values()):
            raise ValueError("output overlaps an input")
        initial = {key: fingerprint(p) for key, p in inputs.items()}
        if not inputs["disc"].is_dir():
            raise ValueError("disc must be an extracted directory")
        polls = record_count(inputs["recording"]) if "recording" in inputs else None
        env = {key: value for key, value in os.environ.items()
               if not key.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
        env.update(PS2_RTC_FIXED_UTC=str(args.rtc), PS2_HOST_AUDIO="0",
                   PS2_SPEED_PERCENT="0", PS2_VU1_ASYNC="0", PS2_GS_ASYNC="0",
                   PS2_NATIVE_ALU_CERTIFICATES="0", PS2_TRACE_BUFFERED="1",
                   PS2_DISPATCH_TRACE_EVERY=str(args.trace_every),
                   PS2_STATE_TRACE_FIRST="1", PS2_STATE_TRACE_LAST=str(args.max_dispatches),
                   PS2_STATE_TRACE_EVERY=str(args.trace_every),
                   PS2_REPORT_SNAPSHOT_MS="0", PS2_RUNTIME_PROFILE="0",
                   PS2_REPORT_HOTSPOTS="0", PS2_REPORT_BOUNDARY_TIMING="0")
        for key, variable in (("memcard", "PS2_MEMCARD"), ("recording", "PS2_PAD0_REPLAY"),
                              ("iop_aot", "PS2_IOP_AOT"), ("vu1_aot", "PS2_VU1_AOT")):
            if key in inputs:
                env[variable] = str(inputs[key])
        out.mkdir(parents=True)
        report = {"schema": "ee-fixed-inventory-replay-v1", "complete": False,
                  "input_hashes": initial, "settings": {
                      "max_dispatches": args.max_dispatches, "trace_every": args.trace_every,
                      "rtc": args.rtc, "opt": args.opt, "webgpu": args.webgpu,
                      "compile_timeout": args.compile_timeout, "execution_timeout": args.timeout,
                      "runtime_environment": {k: v for k, v in env.items() if k.startswith("PS2_")}},
                  "runs": {}, "limitations": [
                      "fixed static inventory; no dynamic expansion",
                      "IOP and VU1 use identical native captures or the same interpreter in both arms",
                      "host audio disabled; no audio waveform or presentation pacing claim",
                      "bounded replay, not a retail compatibility verdict"]}
        inventory = out / "inventory"
        command = [sys.executable, str(TOOLS / "compare_ee_c23_inventory.py"),
                   str(inputs["elf"]), "--ee-recomp", str(inputs["ee_recomp"]),
                   "--llvm-to-c", str(inputs["llvm_to_c"]), "--clang", str(inputs["clang"]),
                   "--out", str(inventory), "--opt", str(args.opt), "--jobs", str(args.jobs),
                   "--timeout", str(args.compile_timeout)]
        subprocess.run(command, check=True, env=env)
        receipt = read_json(inventory / "comparison.json")
        if not receipt["complete"]:
            raise ValueError("incomplete production inventory")
        report["inventory_sha256"] = sha(inventory / "comparison.json")
        report["module_count"] = receipt["module_count"]
        for backend in ("llvm", "c23"):
            arm = out / backend
            arm.mkdir()
            library = inventory / backend / "link" / (
                "game.dll" if sys.platform == "win32" else "game.so")
            if sha(library) != receipt["backends"][backend]["library_sha256"]:
                raise ValueError(f"{backend} library receipt mismatch")
            command = [str(inputs["runner"]), str(inputs["elf"]), str(library),
                       "--disc-folder=" + str(inputs["disc"]),
                       "--hle-startup", "--kseg-ram", "--memcard-discard-writes",
                       "--ee-clock=reference-compat", "--loop-budget=1000000",
                       "--loop-yield-resumes=16", "--sif-poll-limit=2048",
                       f"--max-dispatches={args.max_dispatches}", "--trace",
                       "--report=" + str(arm / "report.json")]
            if args.webgpu:
                command.append("--gs-webgpu-snapshot=" + str(arm / "gs.ppm"))
            start = time.monotonic()
            with (arm / "stdout.log").open("wb") as stdout, (arm / "stderr.log").open("wb") as stderr:
                result = subprocess.run(command, env=env, stdout=stdout, stderr=stderr,
                                        timeout=args.timeout, check=False)
            report["runs"][backend] = {"command": command, "exit": result.returncode,
                                       "wall_seconds": time.monotonic() - start}
            if sha(library) != receipt["backends"][backend]["library_sha256"]:
                raise ValueError(f"{backend} library changed during execution")
            if not (arm / "report.json").is_file():
                raise ValueError(f"{backend} missing terminal report")
            state = read_json(arm / "report.json")
            report["runs"][backend].update(
                dispatches=state["dispatches"], final_pc=state["final_pc"],
                exit_name=state["exit_name"], report_sha256=sha(arm / "report.json"))
            if polls is not None:
                pad = replay_summary(arm / "stderr.log")
                report["runs"][backend]["pad"] = pad
                if pad != {"consumed": polls, "total": polls, "valid": True}:
                    raise ValueError(f"{backend} controller replay incomplete")
        if initial != {key: fingerprint(p) for key, p in inputs.items()}:
            raise ValueError("replay inputs changed")
        left, right = out / "llvm", out / "c23"
        trace = trace_comparison(left / "stdout.log", right / "stdout.log")
        report["trace"] = trace
        a, b = architectural_report(left / "report.json"), architectural_report(right / "report.json")
        differences = list(report_differences(a, b))
        report["different_report_fields"] = differences
        ca = checkpoints(left / "stdout.log") + checkpoints(left / "stderr.log")
        cb = checkpoints(right / "stdout.log") + checkpoints(right / "stderr.log")
        report["checkpoint_counts"] = [len(ca), len(cb)]
        expected_samples = (args.max_dispatches - 1) // args.trace_every + 1
        report["expected_checkpoint_count"] = expected_samples
        report["checkpoints_equal"] = ca == cb
        if args.webgpu:
            report["graphics_sha256"] = {arm.name: sha(arm / "gs.ppm") for arm in (left, right)}
        if (differences or len(ca) != expected_samples or ca != cb or not trace["common_samples"] or
                trace["different_common_samples"] or trace["unpaired_samples"] or
                report["runs"]["llvm"]["exit"] != report["runs"]["c23"]["exit"] or
                (args.webgpu and len(set(report["graphics_sha256"].values())) != 1)):
            raise ValueError("fixed-inventory execution differs; inspect comparison and raw reports")
        if (a["snapshot_kind"] != "stopped" or a["dispatches"] != args.max_dispatches or
                report["runs"]["llvm"]["exit"] != 4 or a.get("timing_observer_failed") or
                a.get("m2_iop_guest_fault")):
            raise ValueError("matched execution stopped before requested budget or reported a fault")
        report["complete"] = True
        print(f"Matched fixed-inventory execution: {a['dispatches']} dispatches; "
              f"{trace['common_samples']} shared trace samples")
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        if report is not None:
            report["error"] = str(error)
        print(f"EE replay comparison refused: {error}", file=sys.stderr)
        return 1
    finally:
        if report is not None:
            (out / "replay-comparison.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
