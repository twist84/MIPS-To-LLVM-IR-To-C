#!/usr/bin/env python3
"""P2: reuse the exact P1 PGO runner for matched window/audio/field comparisons."""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import sys
import subprocess
import zipfile

import launch_ps2_data_patch as launch
import replay_ps2_patch_host_pgo as host
import replay_ps2_patch_optimization as replay
from replay_relaxed_runtime import compare, execute, require, validate_retained_pair

PRIOR_SHA = "162ea4be62c4bea8c6cfbc581cfed8435c2f1b16fa781b4a18bb70eedef8bc49"
P2_SHA = "a3d28bd4f1e1b2befc0ccd98a25932a3f29a9c300511345731c2f71ff0e99eb0"
P3_SHA = "387ffbd741b560ff7e8c6a66122a6fbd06e8af0d190399221501621ce03b5af5"
FIELD_JOIN = {"PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN": "0",
              "PS2_VIF1_DETERMINISTIC_BATCH": "0"}


def matrix():
    # Same runner; no changes to guest IR or host code. Readbacks are kept
    # out of the throughput arms because they introduce an extra GS fence.
    suites = (
        ("unlimited", True, 0, 0, False, (
            ("deterministic", {}), ("field-join", FIELD_JOIN),
            ("field-join-interval2", dict(FIELD_JOIN, PS2_GS_PRESENT_INTERVAL="2")))),
        ("locked-audio", True, 100, 0, True, (
            ("deterministic", {}), ("field-join", FIELD_JOIN))),
        ("field-captures", True, 0, 120, False, (
            ("deterministic", {}), ("field-join", FIELD_JOIN))),
    )
    for suite, window, speed, dump, audio, arms in suites:
        for repeat, order in enumerate((arms, tuple(reversed(arms))), 1):
            for name, flags in order:
                yield suite, repeat, name, window, speed, dump, audio, flags


def p3_matrix():
    iop = {"PS2_IOP_COALESCE_IDLE_TURNS": "1", "PS2_IOP_FAST_QUIET_TURNS": "1",
           "PS2_IOP_REUSE_READY_CACHE": "1", "PS2_SPU2_CLOCK_FAST_PATH": "1"}
    vif = {"PS2_VIF1_REUSE_STAGED_CODE": "1", "PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT": "1",
           "PS2_VIF1_PREPARE_NARROW_UNPACK": "1"}
    arms = (
        ("field-join", FIELD_JOIN),
        ("iop", dict(FIELD_JOIN, **iop)),
        ("vif", dict(FIELD_JOIN, **vif)),
        ("shared-l3", dict(FIELD_JOIN, PS2_HOST_CORE_PLACEMENT="shared-l3")),
        ("combined", dict(FIELD_JOIN, **iop, **vif)),
    )
    for repeat, order in enumerate((arms, tuple(reversed(arms))), 1):
        for name, flags in order:
            yield "throughput", repeat, name, True, 0, 0, False, flags
    profile = {"PS2_RUNTIME_PROFILE": "1", "PS2_PROFILE_IOP_SERVICE": "1",
               "PS2_VU1_WORKER_PROFILE": "1", "PS2_PROFILE_EE_PHASES": "1"}
    for name, flags in (("deterministic", {}), ("field-join", FIELD_JOIN)):
        yield "attribution", 1, name, True, 0, 0, False, dict(flags, **profile)


def p4_matrix():
    arms = (
        ("field-join", FIELD_JOIN),
        ("poll-stride2", dict(FIELD_JOIN, PS2_VU1_BACKGROUND_POLL_STRIDE="2")),
        ("poll-stride4", dict(FIELD_JOIN, PS2_VU1_BACKGROUND_POLL_STRIDE="4")),
        ("fastmem-quad", dict(FIELD_JOIN, PS2_EE_FASTMEM_QUAD="1")),
        ("fastmem-all", dict(FIELD_JOIN, PS2_EE_FASTMEM_WORD="1",
                            PS2_EE_FASTMEM_SCALAR="1", PS2_EE_FASTMEM_QUAD="1")),
        ("lean-reporting", dict(FIELD_JOIN, PS2_REPORT_SNAPSHOT_MS="60000",
                               PS2_REPORT_CLOCK_STRIDE="4096")),
        ("idle-lookup", dict(FIELD_JOIN, PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="1")),
    )
    for repeat, order in enumerate((arms, tuple(reversed(arms))), 1):
        for name, flags in order:
            yield "throughput", repeat, name, True, 0, 0, False, flags
    yield "attribution", 1, "field-join", True, 0, 0, False, dict(
        FIELD_JOIN, PS2_RUNTIME_PROFILE="1", PS2_PROFILE_IOP_SERVICE="1",
        PS2_PROFILE_IOP_KERNEL="1", PS2_PROFILE_EE_PHASES="1",
        PS2_VU1_WORKER_PROFILE="1")


def iop_kernel_evidence(stderr):
    rows = {}
    for kind, phase, batches, calls, ns in re.findall(
            r"(?m)^IOP kernel profile: kind=(no_guest|guest) phase=(\w+) "
            r"sampled_batches=(\d+) calls=(\d+) ns=(\d+)\r?$", stderr):
        key = kind + "/" + phase
        require(key not in rows, "duplicate IOP kernel attribution phase")
        rows[key] = {"sampled_batches": int(batches), "calls": int(calls),
                     "ns": int(ns)}
    phases = ("wake_irq", "ready", "idle_deadline", "idle_advance",
              "guest_context", "guest_cpu")
    require(set(rows) == {kind + "/" + phase for kind in ("no_guest", "guest")
                          for phase in phases}, "incomplete IOP kernel attribution")
    for kind in ("no_guest", "guest"):
        require(len({rows[kind + "/" + phase]["sampled_batches"]
                     for phase in phases}) == 1, "inconsistent IOP sample counts")
    return rows


def verify_p4_markers(stdout, stderr, flags):
    lines = stdout.splitlines()
    stride = flags.get("PS2_VU1_BACKGROUND_POLL_STRIDE", "1")
    require("VU1 background poll stride: " + stride in lines, "poll stride differs")
    for key, prefix in (
            ("PS2_EE_FASTMEM_WORD", "EE fastmem word: enabled"),
            ("PS2_EE_FASTMEM_SCALAR", "EE fastmem scalar: enabled"),
            ("PS2_EE_FASTMEM_QUAD", "EE fastmem quad: enabled")):
        if flags.get(key) == "1":
            require(any(line.startswith(prefix) for line in lines),
                    "requested fastmem path not configured: " + key)
    if flags.get("PS2_REPORT_SNAPSHOT_MS"):
        require("EE report snapshots: every 60000 ms (native dispatch slice unchanged)"
                in stderr.splitlines() and "EE report clock stride: 4096" in lines,
                "reporting cadence differs")


def read_prior(path, destination, phase="p2"):
    require(replay.digest(path) == {"p2": PRIOR_SHA, "p3": P2_SHA, "p4": P3_SHA}[phase],
            "prior archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P1 archive CRC failure")
        if phase == "p4":
            receipt = json.loads(archive.read("relaxed-p3.json"))
            require(receipt["schema"] == "ps2-relaxed-runtime-p3-v1" and
                    receipt["error"] is None and receipt["prior_sha256"] == P2_SHA and
                    len(receipt["runs"]) == 12, "P3 matrix incomplete")
            controls = [row for row in receipt["runs"]
                        if row["suite"] == "throughput" and row["arm"] == "field-join"]
            require(len(controls) == 2 and all(row["fields"] == 2508 and
                    row["comparison"]["raw_image_match"] for row in controls),
                    "P3 field-join control differs")
            for row in receipt["runs"]:
                folder = row["folder"]
                require(host.sha_bytes(archive.read(folder + "/report.json")) == row["report_sha256"] and
                        host.sha_bytes(archive.read(folder + "/gs-webgpu.ppm")) == row["raw_sha256"] and
                        host.sha_bytes(archive.read(folder + "/gs-webgpu-display.ppm")) ==
                        row["display_sha256"], "P3 archived report or image differs")
            receipt["runners"] = {"use": receipt["runner"]}
            receipt["source"] = receipt["runner_source"]
        elif phase == "p3":
            receipt = json.loads(archive.read("relaxed-window.json"))
            require(receipt["schema"] == "ps2-relaxed-window-validation-v1" and
                    receipt["error"] is None and receipt["prior_sha256"] == PRIOR_SHA and
                    len(receipt["runs"]) == 14, "P2 matrix incomplete")
            captures = [row for row in receipt["runs"] if row["suite"] == "field-captures"]
            require(len(captures) == 4 and all(row["fields"] == 2508 and
                    row["comparison"]["raw_image_match"] and
                    row["frame_comparison"]["common"] == 21 and
                    row["frame_comparison"]["exact"] == 21 for row in captures),
                    "P2 visual evidence differs")
            receipt["runners"] = {"use": receipt["runner"]}
            receipt["source"] = receipt["runner_source"]
        else:
            receipt = json.loads(archive.read("relaxed-runtime.json"))
            require(receipt["schema"] == "ps2-relaxed-runtime-matrix-v1" and
                    receipt["error"] is None and receipt["host_pgo"] == "fresh" and
                    len(receipt["runs"]) == 20, "P1 matrix incomplete")
        require(receipt["source"]["r5900"] == "c62c5fa5c02d90461c5d0128f4ac5d547326be6b",
                "P1 runtime source differs")
        hashes = {"ee_game_runner.exe": receipt["runners"]["use"]["sha256"],
                  **receipt["runners"]["use"]["dependencies"]}
        destination.mkdir()
        for name, digest in hashes.items():
            require(Path(name).name == name, "invalid runner artifact filename")
            raw = archive.read("runner-use/" + name)
            require(host.sha_bytes(raw) == digest, "P1 runner member differs: " + name)
            (destination / name).write_bytes(raw)
        require(host.sha_bytes(archive.read("data-vsync.txt")) ==
                receipt["authentication"]["plan_sha256"], "P1 patch plan differs")
    return receipt, destination / "ee_game_runner.exe"


def audio_evidence(stdout):
    lines = [line for line in stdout.splitlines() if line.startswith("IOP host audio: status=")]
    require(len(lines) == 1, "missing or ambiguous host audio summary")
    values = dict(re.findall(r"(\w+)=([^\s]+)", lines[0]))
    keys = ("produced", "queued", "consumed", "dropped", "underrun", "discarded",
            "callbacks", "depth", "max_depth", "shutdown_depth", "prebuffer_silence",
            "rebuffer_events", "device_rate", "device_channels")
    result = {key: int(values[key]) for key in keys}
    require(all(value >= 0 for value in result.values()), "negative audio accounting")
    result["status"] = values["status"]
    return result


def frame_evidence(folder):
    frames = {}
    log = (folder / "stderr.log").read_text(encoding="utf-8", errors="replace")
    for field, width, height, source in re.findall(
            r"(?m)^EE frame dump: field=(\d+) size=(\d+)x(\d+) source=([^\r\n]+)", log):
        number = int(field)
        require(number not in frames, "duplicate field capture")
        path = folder / "frames" / f"field-{number:08d}.ppm"
        data = path.read_bytes()
        magic, dimensions, maximum, pixels = data.split(b"\n", 3)
        w, h = map(int, dimensions.split())
        require(magic == b"P6" and maximum == b"255" and w == int(width) and
                h == int(height) and w > 0 and h > 0 and len(pixels) == w * h * 3,
                "invalid field capture")
        frames[number] = {"sha256": host.sha_bytes(data), "width": w, "height": h,
                          "source": source}
    require(bool(frames), "no field captures")
    return frames


def compare_frames(control, candidate):
    common = sorted(control.keys() & candidate.keys())
    return {"common": len(common),
            "exact": sum(control[field] == candidate[field] for field in common),
            "different_fields": [field for field in common if control[field] != candidate[field]],
            "control_only": sorted(control.keys() - candidate.keys()),
            "candidate_only": sorted(candidate.keys() - control.keys())}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for name in ("prior", "pair", "generation", "pair-patch-dir", "data-patch-dir",
                 "disc-folder", "memcard", "recording", "guest-dir", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--timeout-seconds", type=int, default=900)
    parser.add_argument("--phase", choices=("p2", "p3", "p4"), default="p2")
    args = parser.parse_args()
    args.max_dispatches = 40000000
    schemas = {"p2": "ps2-relaxed-window-validation-v1", "p3": "ps2-relaxed-runtime-p3-v1",
               "p4": "ps2-relaxed-runtime-p4-v1"}
    summary = {"schema": schemas[args.phase], "runs": [], "error": None,
               "performance_accepted": False, "functional_review_required": True}
    created = False
    try:
        for key, value in vars(args).items():
            if isinstance(value, Path):
                setattr(args, key, value.resolve(strict=key != "out"))
        require(args.timeout_seconds > 0 and not Path(str(args.out) + ".zip").exists(),
                "invalid timeout or output archive already exists")
        require(not any(args.out.is_relative_to(path) or path.is_relative_to(args.out)
                        for path in (args.prior, args.pair, args.generation, args.guest_dir,
                                     args.disc_folder, args.memcard, args.recording,
                                     args.pair_patch_dir, args.data_patch_dir, args.elf)),
                "output overlaps retained inputs")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        prior, runner = read_prior(args.prior, args.out / "runner-use", args.phase)
        root = Path(__file__).resolve().parents[1]
        source = host.git_identity(root)
        require(source["r5900"] == prior["source"]["r5900"],
                "current runtime pin differs from P1 runner")
        fixed = {key: replay.digest(getattr(args, key)) for key in ("memcard", "recording")}
        require(fixed == prior["inputs"] and args.memcard.stat().st_size == 8650752 and
                args.disc_folder.is_dir(), "P1 workload differs")
        libraries = tuple(args.guest_dir / ("guest-pgo-" + arm) / "use" / "game-translated.dll"
                          for arm in ("original", "projected"))
        groups = prior["authentication"]["groups"]
        def validate(pair, elf, patches):
            return validate_retained_pair(pair, elf, patches, prior)
        plan_path = args.out / "data-vsync.txt"

        def authenticate():
            require(host.git_identity(root) == source and
                    {key: replay.digest(getattr(args, key)) for key in fixed} == fixed and
                    replay.digest(runner) == prior["runners"]["use"]["sha256"] and
                    host.dependencies(runner) == prior["runners"]["use"]["dependencies"] and
                    {arm: replay.digest(path) for arm, path in zip(("original", "projected"), libraries)} ==
                    prior["library_sha256"], "P1 runner, library or workload identity changed")
            plan, auth = launch.authenticate(args.elf, args.pair, args.pair_patch_dir,
                                             args.generation, args.data_patch_dir, groups, runner, True,
                                             pair_validator=validate)
            require(auth == prior["authentication"], "P1 patch authentication differs")
            if plan_path.exists():
                require(plan_path.read_bytes() == plan, "P1 plan changed")
            else:
                plan_path.write_bytes(plan)
            return auth

        auth = authenticate()
        env = {key: value for key, value in os.environ.items()
               if not key.startswith(("PS2_", "EE_WEBGPU_")) and key != "LLVM_PROFILE_FILE"}
        env.update(prior["environment"], PS2_MEMCARD=str(args.memcard))
        summary.update(source=source, runner_source=prior["source"],
                       prior_sha256={"p2": PRIOR_SHA, "p3": P2_SHA, "p4": P3_SHA}[args.phase],
                       authentication=auth, inputs=fixed, library_sha256=prior["library_sha256"],
                       environment=prior["environment"], runner=prior["runners"]["use"],
                       disc_contents_hashed=False)
        controls, frame_controls = {}, {}
        cases = {"p2": matrix, "p3": p3_matrix, "p4": p4_matrix}[args.phase]()
        for suite, repeat, name, window, speed, dump, audio, flags in cases:
            folder = args.out / f"{suite}-{repeat}-{name}"
            print("Relaxed window validation:", folder.name, flush=True)
            run_env = dict(env, **flags)
            run_env["PS2_HOST_AUDIO"] = "1" if audio else "0"
            row, state = execute(args, runner, libraries, plan_path, auth, run_env,
                                 folder, window, speed, frame_dump_interval=dump)
            row.update(suite=suite, repeat=repeat, arm=name, folder=folder.name,
                       flags=flags, speed_percent=speed, diagnostic=bool(dump) or suite == "attribution")
            if suite == "attribution":
                report = json.loads((folder / "report.json").read_text(encoding="utf-8"))
                require(report["runtime_profile"]["enabled"] is True, "missing attribution profile")
                row["runtime_profile"] = report["runtime_profile"]
                if args.phase == "p4":
                    row["iop_kernel"] = iop_kernel_evidence((folder / "stderr.log").read_text(
                        encoding="utf-8", errors="replace"))
            stdout = (folder / "stdout.log").read_text(encoding="utf-8", errors="replace")
            if args.phase == "p4":
                verify_p4_markers(stdout, (folder / "stderr.log").read_text(
                    encoding="utf-8", errors="replace"), flags)
            row["audio"] = audio_evidence(stdout)
            if suite not in controls:
                controls[suite] = (row, state)
            control, control_state = controls[suite]
            row["comparison"] = compare(row, state, control, control_state)
            if dump:
                frames = frame_evidence(folder)
                if suite not in frame_controls:
                    frame_controls[suite] = frames
                row["frames"] = frames
                row["frame_comparison"] = compare_frames(frame_controls[suite], frames)
            summary["runs"].append(row)
            require(authenticate() == auth, "P1 authentication changed")
        summary["means"] = {
            suite + "/" + name: {
                "late_guest_fields_per_second": statistics.mean(r["late"]["guest_fields_per_second"] for r in rows),
                "late_present_calls_per_second": statistics.mean(r["late"]["presents_per_second"] for r in rows),
                "wall_seconds": statistics.mean(r["wall_seconds"] for r in rows),
                "audio": [r["audio"] for r in rows],
            }
            for suite, name in sorted({(r["suite"], r["arm"]) for r in summary["runs"]
                                       if r["suite"] != "attribution"})
            if (rows := [r for r in summary["runs"] if r["suite"] == suite and r["arm"] == name])
        }
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError,
            zipfile.BadZipFile) as error:
        summary["error"] = str(error)
        print("Relaxed window validation stopped:", error, file=sys.stderr)
    finally:
        if created:
            receipt_name = {"p2": "relaxed-window.json", "p3": "relaxed-p3.json",
                            "p4": "relaxed-p4.json"}[args.phase]
            (args.out / receipt_name).write_text(json.dumps(summary, indent=2) + "\n",
                                                        encoding="utf-8")
            with zipfile.ZipFile(str(args.out) + ".zip", "x", zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file():
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", str(args.out) + ".zip", flush=True)
    return 1 if summary["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
