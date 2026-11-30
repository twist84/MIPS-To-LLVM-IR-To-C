#!/usr/bin/env python3
"""Compare native headless GS replays; reject any observable output difference."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import time

PREFIX = "GS replay record="
RECORD = re.compile(
    r"GS replay record=(\d+) (?:(read|end) vram=[0-9a-f]{16} draws=\d+"
    r"|clut=[0-9a-f]{16}|display=\d+x\d+ field=\d+ hash=[0-9a-f]{16})"
)


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def replay_records(stdout):
    records = [line for line in stdout.splitlines() if line.startswith(PREFIX)]
    previous = -1
    for index, line in enumerate(records):
        match = RECORD.fullmatch(line)
        if not match or int(match[1]) <= previous:
            raise ValueError("malformed or unordered replay record: " + line)
        previous = int(match[1])
        if (match[2] == "end") != (index == len(records) - 1):
            raise ValueError("missing or premature terminal VRAM record")
    if not records:
        raise ValueError("no replay observations")
    return records


def require_match(expected, actual):
    for index, (left, right) in enumerate(zip(expected, actual)):
        if left != right:
            raise ValueError(f"observation {index} differs:\n  baseline: {left}\n  candidate: {right}")
    if len(expected) != len(actual):
        raise ValueError(f"observation count differs: {len(expected)} != {len(actual)}")


def parse_overrides(values):
    result = {}
    for item in values:
        name, sep, value = item.partition("=")
        if not sep or not name.startswith("PS2_") or name == "PS2_GS_CAPTURE":
            raise ValueError("expected PS2_NAME=value (capture is forbidden)")
        if name in result:
            raise ValueError("duplicate override: " + name)
        result[name] = value
    return result


def run_one(exe, capture, env, out, label, timeout, report):
    start = time.perf_counter_ns()
    result = subprocess.run([str(exe), "--replay", str(capture)],
                            cwd=exe.parent, env=env, capture_output=True,
                            timeout=timeout, check=False)
    elapsed = time.perf_counter_ns() - start
    (out / (label + ".stdout.txt")).write_bytes(result.stdout)
    (out / (label + ".stderr.txt")).write_bytes(result.stderr)
    report.append({"label": label, "wall_ns": elapsed, "returncode": result.returncode})
    if result.returncode:
        raise ValueError(f"{label}: replay exited {result.returncode}; see logs")
    records = replay_records(result.stdout.decode("utf-8", errors="strict"))
    return records, elapsed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path)
    parser.add_argument("--candidate", type=Path,
                        help="defaults to baseline executable")
    parser.add_argument("--capture", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path,
                        help="new directory; existing results are never overwritten")
    parser.add_argument("--baseline-env", action="append", default=[])
    parser.add_argument("--candidate-env", action="append", default=[])
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--timeout", type=float, default=300)
    args = parser.parse_args()
    if args.runs < 1 or args.timeout <= 0:
        parser.error("runs and timeout must be positive")

    out = args.out.resolve()
    report = None
    try:
        baseline = args.baseline.resolve(strict=True)
        candidate = (args.candidate or baseline).resolve(strict=True)
        capture = args.capture.resolve(strict=True)
        baseline_env = parse_overrides(args.baseline_env)
        candidate_env = parse_overrides(args.candidate_env)
        env = {k: v for k, v in os.environ.items()
               if k.upper() != "PS2_GS_CAPTURE"}
        env["EE_WEBGPU_REQUIRE_ADAPTER"] = "1"
        inherited = {k: v for k, v in env.items()
                     if k.upper().startswith(("PS2_", "EE_WEBGPU_", "WGPU_", "VK_"))}
        envs = {"baseline": env | baseline_env, "candidate": env | candidate_env}
        executables = {"baseline": baseline, "candidate": candidate}
        identities = {k: sha256(v) for k, v in executables.items()}
        capture_sha = sha256(capture)
        out.mkdir(parents=True, exist_ok=False)
        report = {
            "schema": "gs-headless-comparison-v1",
            "accepted": False,
            "capture": {"path": str(capture), "sha256": capture_sha},
            "executables": {k: {"path": str(v), "sha256": identities[k]}
                            for k, v in executables.items()},
            "inherited_graphics_environment": inherited,
            "overrides": {"baseline": baseline_env, "candidate": candidate_env},
            "timing_scope": "process_wall_including_adapter_init_readbacks_and_hashing",
            "runs": [],
        }
        expected = None
        timings = {"baseline": [], "candidate": []}
        # One untimed-for-summary warmup per arm, then alternate pair order.
        for iteration in range(args.runs + 1):
            order = ("baseline", "candidate") if iteration % 2 == 0 else ("candidate", "baseline")
            for arm in order:
                label = f"{arm}-{iteration:03d}"
                records, elapsed = run_one(executables[arm], capture, envs[arm],
                                           out, label, args.timeout, report["runs"])
                if expected is None:
                    expected = records
                    report["observations"] = expected
                require_match(expected, records)
                if iteration:
                    timings[arm].append(elapsed)
        if sha256(capture) != capture_sha or any(
                sha256(path) != identities[arm] for arm, path in executables.items()):
            raise ValueError("capture or executable changed during measurement")
        medians = {arm: statistics.median(values) for arm, values in timings.items()}
        report["median_wall_ns"] = medians
        report["baseline_over_candidate"] = medians["baseline"] / medians["candidate"]
        report["accepted"] = True
        print("GS replay observations match exactly")
        print(f"Process-wall speed ratio: {report['baseline_over_candidate']:.4f}x")
        return 0
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        if report is not None:
            report["error"] = str(error)
        print("GS comparison refused: " + str(error), file=sys.stderr)
        return 1
    finally:
        if report is not None:
            (out / "comparison.json").write_text(
                json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    sys.exit(main())
