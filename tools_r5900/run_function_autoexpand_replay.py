#!/usr/bin/env python3
"""Watch a full boot-session replay while measuring EE auto-expansion discoveries."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_GAME = "SLUS_214.42_DE2DF62D"
DEFAULT_ELF = Path("PS2_GAME") / "SLUS_214.42"
DEFAULT_RECORDINGS = (
    Path("runtime") / DEFAULT_GAME / "experiments" /
    "ee-fmac-inline-p5e-comparison" / "baseline" / "stderr.log",
    Path("runtime") / DEFAULT_GAME / "ee-fmac-inline-p5e-comparison" /
    "baseline" / "stderr.log",
)
DEFAULT_WORK_DIR = (
    Path("runtime") / DEFAULT_GAME / "experiments" / "autoexpand-p40"
)
DEFAULT_MEMCARD = Path("runtime") / "memcards" / "slot1.ps2"
EXPECTED_BASELINE_FUNCTIONS = 15601


def rooted(path):
    path = Path(path)
    return path if path.is_absolute() else ROOT / path


def read_functions(metadata_path):
    metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
    functions = metadata.get("functions")
    if not isinstance(functions, list):
        raise ValueError(f"function metadata has no functions list: {metadata_path}")
    addresses = {int(item["vaddr"], 0) for item in functions}
    if len(addresses) != len(functions):
        raise ValueError(f"function metadata contains duplicate entries: {metadata_path}")
    if metadata.get("function_count") != len(functions):
        raise ValueError(f"function_count does not match manifest: {metadata_path}")
    return metadata, addresses


def validate_recording(path):
    raw = path.read_text(encoding="utf-8", errors="replace")
    samples = re.findall(r"(?m)^PAD0 input: ", raw)
    footers = re.findall(r"(?m)^PAD0 input summary: record (\d+)\s*$", raw)
    if not samples or len(footers) != 1 or int(footers[0]) != len(samples):
        raise ValueError(
            f"incomplete PAD0 recording: found {len(samples)} samples and "
            f"footer {footers!r} in {path}"
        )
    return len(samples)


def run_logged(command, *, cwd, env, log_path):
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("w", encoding="utf-8", newline="") as log_file:
        result = subprocess.run(
            command, cwd=cwd, env=env, stdout=log_file,
            stderr=subprocess.STDOUT, check=False,
        )
    return result.returncode


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--elf", type=Path, default=DEFAULT_ELF)
    parser.add_argument("--recording", type=Path, default=None)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--work-dir", type=Path, default=DEFAULT_WORK_DIR)
    parser.add_argument("--memcard", type=Path, default=DEFAULT_MEMCARD)
    parser.add_argument("--max-dispatches", type=int, default=None)
    parser.add_argument("--emit-opt", type=int, choices=range(6), default=5)
    parser.add_argument("--emit-jobs", type=int, choices=range(1, 33), default=8)
    parser.add_argument("--speed-percent", type=int, choices=range(1001), default=0)
    parser.add_argument("--timeout-seconds", type=int, default=None)
    parser.add_argument("--auto-expand", type=int, default=128)
    parser.add_argument("--auto-expand-table", type=int, default=24)
    parser.add_argument(
        "--expected-baseline-functions", type=int,
        default=EXPECTED_BASELINE_FUNCTIONS,
    )
    args = parser.parse_args(argv)

    elf = rooted(args.elf).resolve(strict=True)
    if args.recording is not None:
        recording = rooted(args.recording).resolve(strict=True)
    else:
        recording = next(
            (candidate for candidate in (ROOT / path for path in DEFAULT_RECORDINGS)
             if candidate.is_file()),
            None,
        )
        if recording is None:
            checked = ", ".join(str(ROOT / path) for path in DEFAULT_RECORDINGS)
            raise ValueError(f"P5e PAD recording not found; checked: {checked}")
        recording = recording.resolve(strict=True)
    build_dir = rooted(args.build_dir).resolve(strict=True)
    memcard = rooted(args.memcard).resolve(strict=True)
    work_dir = rooted(args.work_dir).resolve()
    disc_dir = ROOT / "PS2_GAME"
    run_game = ROOT / "tools_r5900" / "run_game.py"
    run_boot_session = ROOT / "tools_r5900" / "run_boot_session.py"
    if not run_game.is_file():
        raise ValueError(f"run_game.py not found: {run_game}")
    if not run_boot_session.is_file():
        raise ValueError(f"run_boot_session.py not found: {run_boot_session}")
    if not disc_dir.is_dir():
        raise ValueError(f"disc folder not found: {disc_dir}")
    if args.expected_baseline_functions <= 0:
        raise ValueError("--expected-baseline-functions must be positive")

    sample_count = validate_recording(recording)
    sys.path.insert(0, str(ROOT / "tools_r5900"))
    import shared_ee_ir

    work_dir.mkdir(parents=True, exist_ok=True)
    metadata_path = shared_ee_ir.ir_directory(work_dir) / "ee_functions.json"
    env = os.environ.copy()
    env.update({
        "PS2_MEMCARD": str(memcard),
        "PS2_RTC_FIXED_UTC": "1795671645",
        "PS2_IDLE_SKIP": "1",
        "PS2_GS_PACKED_DIRECT": "1",
        "PS2_VU1_AOT": "static",
        "PS2_VU1_REQUIRE_NATIVE": "1",
        "PS2_HOST_AUDIO": "0",
        "PS2_RUNTIME_PROFILE": "0",
        "PS2_REPORT_HOTSPOTS": "0",
        "PS2_REPORT_BOUNDARY_TIMING": "0",
        "PS2_PROFILE_PCS": "0",
        "PS2_REPORT_CLOCK_STRIDE": "256",
        "PS2_SKIP_DISABLED_PROFILE_SCOPES": "1",
        "PS2_IOP_FAST_QUIET_TURNS": "0",
        "PS2_IOP_COALESCE_IDLE_TURNS": "0",
        "PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP": "0",
    })
    env["PS2_PAD0_REPLAY"] = str(recording)
    rom0 = env.get("PS2_IOP_ROM0")
    if rom0:
        rom0_path = Path(rom0).expanduser().resolve()
        if not rom0_path.is_file():
            raise ValueError(f"PS2_IOP_ROM0 does not exist: {rom0_path}")
        env["PS2_IOP_ROM0"] = str(rom0_path)
    else:
        cached_rom0 = ROOT / "build" / "openps2bios" / "rom0.bin"
        if cached_rom0.is_file():
            env["PS2_IOP_ROM0"] = str(cached_rom0.resolve())
        else:
            raise ValueError(
                "A full recorded gameplay replay requires a local IOP ROM0. "
                "Set PS2_IOP_ROM0 or place the verified image at "
                f"{cached_rom0}; the ELF-only HLE run does not start IOP modules."
            )
    for name in (
        "PS2_PAD0_SCRIPT", "PS2_PAD0_RECORD",
        "PS2_PAD0_CROSS_FIRST_POLL", "PS2_PAD0_CROSS_POLL_COUNT",
    ):
        env.pop(name, None)

    if not metadata_path.is_file():
        prepare_command = [
            sys.executable, str(run_game), str(elf),
            "--build-dir", str(build_dir),
            "--work-dir", str(work_dir),
            "--functions=all",
            f"--emit-opt={args.emit_opt}",
            f"--emit-jobs={args.emit_jobs}",
            "--disc-folder", str(disc_dir),
            "--link-only",
        ]
        prepare_log = work_dir / "autoexpand-prepare.log"
        print(f"Preparing the static function set; log: {prepare_log}", flush=True)
        prepare_code = run_logged(
            prepare_command, cwd=ROOT, env=env, log_path=prepare_log,
        )
        if prepare_code != 0:
            print(f"Static preparation failed with exit code {prepare_code}.", file=sys.stderr)
            return prepare_code
        metadata_path = shared_ee_ir.ir_directory(work_dir) / "ee_functions.json"

    if not metadata_path.is_file():
        raise ValueError(f"static function metadata not found: {metadata_path}")
    metadata, current_addresses = read_functions(metadata_path)
    baseline_path = work_dir / "ee_functions.static-baseline.json"
    if baseline_path.is_file():
        baseline_metadata, baseline_addresses = read_functions(baseline_path)
        if len(baseline_addresses) != args.expected_baseline_functions:
            raise ValueError(
                f"saved baseline has {len(baseline_addresses)} functions; expected "
                f"{args.expected_baseline_functions}"
            )
    else:
        if len(current_addresses) != args.expected_baseline_functions:
            raise ValueError(
                f"current map has {len(current_addresses)} functions, not the expected "
                f"static baseline of {args.expected_baseline_functions}; refusing to "
                "label an already-expanded map as the baseline"
            )
        baseline_metadata = metadata
        baseline_addresses = current_addresses
        baseline_path.write_text(
            json.dumps(baseline_metadata, indent=2) + "\n", encoding="utf-8",
        )

    missing_baseline = baseline_addresses - current_addresses
    if missing_baseline:
        raise ValueError(
            f"current map lost {len(missing_baseline)} entries from the saved baseline"
        )

    log_path = work_dir / "autoexpand-replay.log"
    report_path = work_dir / "autoexpand-report.json"
    command = [
        sys.executable, str(run_boot_session), str(elf),
        "--build-dir", str(build_dir),
        "--config", "Release",
        "--work-dir", str(work_dir),
        "--session-dir", str(work_dir / "session"),
        "--no-recompile",
        "--replay-provenance",
        "--expansion-passes=8",
        f"--expansion-per-pass={args.auto_expand}",
        "--hle-startup",
        "--kseg-ram",
        "--gs-webgpu-window",
        "--disc-root", str(disc_dir),
        "--disc-folder", str(disc_dir),
        f"--emit-opt={args.emit_opt}",
        f"--emit-jobs={args.emit_jobs}",
        f"--speed-percent={args.speed_percent}",
        f"--auto-expand-table={args.auto_expand_table}",
        "--report", str(report_path),
    ]
    if args.max_dispatches is not None:
        command.append(f"--max-dispatches={args.max_dispatches}")
    if args.timeout_seconds is not None:
        command.append(f"--timeout-seconds={args.timeout_seconds}")
    dispatch_limit = (
        str(args.max_dispatches) if args.max_dispatches is not None else "unlimited"
    )
    print(
        f"Opening the WebGPU window and replaying {sample_count} recorded PAD0 "
        f"samples with P40 settings (O{args.emit_opt}, "
        f"dispatch limit {dispatch_limit}, speed target {args.speed_percent}%).",
        flush=True,
    )
    print(f"Combined runner output: {log_path}", flush=True)
    exit_code = run_logged(command, cwd=ROOT, env=env, log_path=log_path)

    final_metadata, final_addresses = read_functions(metadata_path)
    added = sorted(final_addresses - baseline_addresses)
    removed = sorted(baseline_addresses - final_addresses)
    log_text = log_path.read_text(encoding="utf-8", errors="replace")
    pad_replays = [
        {
            "consumed": int(consumed),
            "total": int(total),
            "valid": valid == "1",
        }
        for consumed, total, valid in re.findall(
            r"(?m)^PAD0 input summary: replay consumed=(\d+) total=(\d+) valid=([01])\s*$",
            log_text,
        )
    ]
    summary = {
        "elf": str(elf),
        "recording": str(recording),
        "recorded_pad_samples": sample_count,
        "pad_replay_summaries": pad_replays,
        "pad_replay_consumed_any": any(row["consumed"] > 0 for row in pad_replays),
        "emit_opt": args.emit_opt,
        "emit_jobs": args.emit_jobs,
        "max_dispatches": args.max_dispatches,
        "speed_percent_target": args.speed_percent,
        "baseline_function_count": len(baseline_addresses),
        "final_function_count": len(final_addresses),
        "new_function_count": len(added),
        "removed_function_count": len(removed),
        "new_function_entries": [f"0x{pc:08x}" for pc in added],
        "runner_exit_code": exit_code,
        "timed_out": exit_code == 124,
        "runner_log": str(log_path),
        "runner_report": str(report_path),
    }
    summary_path = work_dir / "autoexpand-function-counts.json"
    summary_path.write_text(
        json.dumps(summary, indent=2) + "\n", encoding="utf-8",
    )
    print(
        f"Function count: {len(baseline_addresses)} -> {len(final_addresses)} "
        f"({len(added)} new, {len(removed)} removed)",
        flush=True,
    )
    print(f"Summary: {summary_path}", flush=True)
    if exit_code != 0:
        print(
            f"Replay exited with code {exit_code}; inspect {log_path}.",
            file=sys.stderr, flush=True,
        )
    return exit_code


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, KeyError, TypeError, json.JSONDecodeError) as error:
        print(f"autoexpand replay: {error}", file=sys.stderr)
        raise SystemExit(1)
