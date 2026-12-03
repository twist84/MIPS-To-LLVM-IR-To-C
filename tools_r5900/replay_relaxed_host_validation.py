#!/usr/bin/env python3
"""P10: authenticate and reuse P9 binaries for repeated and functional validation."""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import zipfile

import host_target_experiment as target
import launch_ps2_data_patch as launch
import launch_ps2_optimized_patch as optimized
import replay_ps2_patch_host_pgo as host
import replay_ps2_patch_optimization as replay
from replay_relaxed_runtime import compare, execute, require, validate_retained_pair
from replay_relaxed_window import audio_evidence, compare_frames, frame_evidence
from spu2_phase_experiment import coverage, flags as clock_flags

P9_SHA = "b52c464fd66b879c54554ca13db46467a025caffdaa00e4a56747c0dc1658b3f"
ARMS = {"field-join": "use", "zen2-no-fma": "zen2-no-fma"}
DUMP_INTERVAL = 120


def matrix():
    names = tuple(ARMS)
    # Keep expensive readback and audio separate from the throughput sample.
    for suite, repeats, relaxed, speed, dump, audio in (
        ("throughput", 4, True, 0, 0, False),
        ("deterministic-captures", 1, False, 0, DUMP_INTERVAL, False),
        ("relaxed-captures", 1, True, 0, DUMP_INTERVAL, False),
        ("locked-audio", 2, True, 100, 0, True),
    ):
        for repeat in range(1, repeats + 1):
            order = names if repeat % 2 else tuple(reversed(names))
            for arm in order:
                flags = clock_flags("field-join", relaxed)
                flags.update(PS2_HOST_AUDIO=str(int(audio)), PS2_SPEED_PERCENT=str(speed),
                             PS2_GS_PRESENT_INTERVAL="1", PS2_GS_ADAPTIVE_PRESENT="0",
                             PS2_VU1_JOIN_AT_FIELD="1")
                yield suite, repeat, arm, speed, dump, flags


def read_prior(path, destination):
    require(replay.digest(path) == P9_SHA, "P9 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None and len(set(archive.namelist())) == len(archive.namelist()),
                "P9 CRC or duplicate entry")
        prior = json.loads(archive.read("relaxed-runtime.json"))
        require(prior["schema"] == "ps2-relaxed-runtime-matrix-v1" and prior["error"] is None and
                prior["host_pgo"] == "retained" and prior["p8_prior_sha256"] == target.P8_SHA and
                prior["eligible_arms"] == ["zen2-no-contract", "zen2-no-fma"] and
                len(prior["runs"]) == 6 and len(prior["deterministic_runs"]) == 4 and
                len(prior["attribution_runs"]) == 3, "P9 matrix incomplete")
        require(host.sha_bytes(archive.read("host.profdata")) == prior["profile_sha256"] and
                host.sha_bytes(archive.read("data-vsync.txt")) == prior["authentication"]["plan_sha256"],
                "P9 profile or plan differs")
        refs = {r["arm"]: r for r in prior["deterministic_runs"]}
        require(set(refs) == set(target.P9_ARMS) and refs["field-join"]["exact"] and
                refs["zen2-no-contract"]["exact"] and refs["zen2-no-fma"]["exact"] and
                not refs["host-zen2"]["exact"] and refs["host-zen2"]["p8_failed_image_reproduced"],
                "P9 deterministic evidence differs")
        for row in [*prior["runs"], *prior["deterministic_runs"], *prior["attribution_runs"]]:
            folder = row["folder"] + "/"
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(host.sha_bytes(archive.read(folder + name)) == row[key], "P9 run file differs")
            require(host.trace_bytes(archive.read(folder + "stdout.log")) == row["trace"], "P9 trace differs")
        ref = refs["field-join"]
        require(all(r["fields"] == ref["fields"] == 2508 and
                    r["raw_sha256"] == ref["raw_sha256"] and r["display_sha256"] == ref["display_sha256"] and
                    r["presentation"]["window_present_succeeded"] == r["fields"] and
                    r["presentation"]["skipped_window_fields"] == 0 for r in prior["runs"]),
                "P9 full-presentation evidence differs")
        for tag, receipt in prior["runners"].items():
            target.build_evidence(archive.read(tag + "-build.log").decode("utf-8", errors="replace"),
                                  "field-join" if tag == "use" else tag, True)
            selected = destination is not None and tag in ARMS.values()
            if selected:
                folder = destination / ("runner-" + tag)
                folder.mkdir()
            hashes = {"ee_game_runner.exe": receipt["sha256"], **receipt["dependencies"]}
            for name, expected in hashes.items():
                require(Path(name).name == name, "invalid runner member name")
                raw = archive.read("runner-" + tag + "/" + name)
                require(host.sha_bytes(raw) == expected, "P9 runner member differs: " + name)
                if selected:
                    (folder / name).write_bytes(raw)
        require(set(prior["runners"]) == {"use", "host-zen2", "zen2-no-contract", "zen2-no-fma"},
                "P9 runner inventory differs")
    return prior, ref


def full_present(row):
    return (row["presentation"]["window_present_succeeded"] == row["fields"] and
            row["presentation"]["skipped_window_fields"] == 0)


def expected_capture_fields(fields):
    # The runner starts at the first nonzero field (1), then advances
    # the next capture deadline by the requested interval.
    return set(range(1, fields + 1, DUMP_INTERVAL))


def exact_frames(comparison):
    return (comparison["common"] > 0 and comparison["exact"] == comparison["common"] and
            not comparison["control_only"] and not comparison["candidate_only"])


def throughput_summary(rows):
    by_arm = {arm: [r for r in rows if r["suite"] == "throughput" and r["arm"] == arm] for arm in ARMS}
    require(all(len(items) == 4 for items in by_arm.values()), "incomplete P10 throughput repeats")
    result = {}
    for arm, items in by_arm.items():
        rates = [r["late"]["guest_fields_per_second"] for r in items]
        times = [r["wall_seconds"] for r in items]
        result[arm] = {"rates": rates, "mean_fields_per_second": statistics.mean(rates),
                       "mean_wall_seconds": statistics.mean(times), "min_rate": min(rates),
                       "max_rate": max(rates)}
    a, b = (result[arm] for arm in ARMS)
    return {"arms": result, "gain": b["mean_fields_per_second"] / a["mean_fields_per_second"] - 1,
            "wall_reduction": 1 - b["mean_wall_seconds"] / a["mean_wall_seconds"],
            "all_candidate_rates_above_control": b["min_rate"] > a["max_rate"]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for name in ("prior", "evidence", "pair", "pair-patch-dir", "generation", "data-patch-dir",
                 "disc-folder", "memcard", "recording", "guest-dir", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--timeout-seconds", type=int, default=900)
    args = parser.parse_args()
    args.max_dispatches = 40000000
    summary = {"schema": "ps2-relaxed-host-validation-p10-v1", "runs": [], "error": None,
               "performance_accepted": False, "functional_review_required": True}
    created = False
    try:
        for key, value in vars(args).items():
            if isinstance(value, Path):
                setattr(args, key, value.resolve(strict=key != "out"))
        require(args.timeout_seconds > 0 and not Path(str(args.out) + ".zip").exists(), "invalid output or timeout")
        require(not any(args.out.is_relative_to(value) or value.is_relative_to(args.out)
                        for key, value in vars(args).items() if isinstance(value, Path) and key != "out"),
                "output overlaps retained inputs")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        prior, ref = read_prior(args.prior, args.out)
        accepted = optimized.accepted_receipt(args.evidence)
        require(prior["inputs"] == accepted["inputs"] and
                host.without_runner(prior["authentication"]) == host.without_runner(accepted["authentication"]) and
                prior["library_sha256"] == accepted["library_sha256"]["pgo"], "P9 accepted workload differs")
        root = Path(__file__).resolve().parents[1]
        source = host.git_identity(root)
        require(source["r5900"] == prior["source"]["r5900"], "P9 runtime pin differs")
        fixed = {key: replay.digest(getattr(args, key)) for key in ("memcard", "recording")}
        require(fixed == prior["inputs"] and args.memcard.stat().st_size == 8650752 and
                args.disc_folder.is_dir(), "P9 card, recording or disc differs")
        libraries = tuple(args.guest_dir / ("guest-pgo-" + arm) / "use" / "game-translated.dll"
                          for arm in optimized.ARMS)
        groups = accepted["authentication"]["groups"]
        plan_path = args.out / "data-vsync.txt"
        env = {key: value for key, value in os.environ.items()
               if not key.startswith(("PS2_", "EE_WEBGPU_")) and key != "LLVM_PROFILE_FILE"}
        env.update(prior["environment"], PS2_MEMCARD=str(args.memcard))
        summary.update(prior_sha256=P9_SHA, source=source, runner_source=prior["source"],
                       profile_sha256=prior["profile_sha256"], inputs=fixed,
                       library_sha256=prior["library_sha256"], native_inventory=prior["native_inventory"],
                       environment=prior["environment"], runners={tag: prior["runners"][tag] for tag in ARMS.values()},
                       authentication=prior["authentication"], disc_contents_hashed=False)
        def authenticate(arm):
            tag = ARMS[arm]
            runner = args.out / ("runner-" + tag) / "ee_game_runner.exe"
            receipt = prior["runners"][tag]
            require(host.git_identity(root) == source and
                    {key: replay.digest(getattr(args, key)) for key in fixed} == fixed and
                    replay.digest(runner) == receipt["sha256"] and host.dependencies(runner) == receipt["dependencies"] and
                    {arm: replay.digest(path) for arm, path in zip(optimized.ARMS, libraries)} ==
                    prior["library_sha256"], "P10 runner, guest or workload changed")
            plan, auth = launch.authenticate(args.elf, args.pair, args.pair_patch_dir,
                                             args.generation, args.data_patch_dir, groups, runner, True,
                                             pair_validator=lambda pair, elf, patches:
                                             validate_retained_pair(pair, elf, patches, accepted))
            require(auth == dict(prior["authentication"], runner_sha256=receipt["sha256"]),
                    "P10 patch authentication differs")
            if plan_path.exists():
                require(plan_path.read_bytes() == plan, "P10 plan changed")
            else:
                plan_path.write_bytes(plan)
            return runner, auth
        controls, frames = {}, {}
        for suite, repeat, arm, speed, dump, flags in matrix():
            runner, auth = authenticate(arm)
            folder = args.out / f"{suite}-{repeat}-{arm}"
            print("P10:", folder.name, flush=True)
            row, state = execute(args, runner, libraries, plan_path, auth, dict(env, **flags),
                                 folder, True, speed, frame_dump_interval=dump, late_end=39500000)
            stdout = (folder / "stdout.log").read_text(encoding="utf-8", errors="replace")
            row.update(suite=suite, repeat=repeat, arm=arm, folder=folder.name, flags=flags,
                       speed_percent=speed, diagnostic=bool(dump), runner_sha256=auth["runner_sha256"],
                       audio=audio_evidence(stdout), clock_coverage=coverage(stdout, "field-join"),
                       prior_raw_match=row["raw_sha256"] == ref["raw_sha256"],
                       prior_display_match=row["display_sha256"] == ref["display_sha256"])
            require(full_present(row), "P10 full presentation failed")
            if suite == "locked-audio":
                require(row["audio"]["callbacks"] > 0 and row["audio"]["produced"] > 0 and
                        row["audio"]["device_rate"] > 0, "P10 audio device not exercised")
            if suite not in controls:
                controls[suite] = (row, state)
            row["comparison"] = compare(row, state, *controls[suite])
            if dump:
                captured = frame_evidence(folder)
                expected = expected_capture_fields(row["fields"])
                require(set(captured) == expected, "P10 field capture coverage differs")
                row["frames"] = captured
                if suite not in frames:
                    frames[suite] = captured
                row["frame_comparison"] = compare_frames(frames[suite], captured)
                row["exact_frames"] = exact_frames(row["frame_comparison"])
            summary["runs"].append(row)
            require(authenticate(arm) == (runner, auth), "P10 authentication changed")
        summary["throughput"] = throughput_summary(summary["runs"])
        summary["all_terminal_images_match_p9"] = all(
            r["prior_raw_match"] and r["prior_display_match"] for r in summary["runs"])
        summary["all_capture_pairs_exact"] = all(r["exact_frames"] for r in summary["runs"] if "exact_frames" in r)
        summary["deterministic_capture_parity"] = all(
            r["comparison"]["guest_report_match"] and r["comparison"]["trace_match"] and
            r["comparison"]["raw_image_match"] and r["comparison"]["fields_delta"] == 0 and
            r["comparison"]["instruction_attempts_delta"] == 0 and r["comparison"]["activation_match"] and
            r["prior_display_match"] and r["exact_frames"]
            for r in summary["runs"] if r["suite"] == "deterministic-captures")
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        summary["error"] = str(error)
        print("P10 stopped:", error, file=sys.stderr)
    finally:
        if created:
            (args.out / "relaxed-p10.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
            with zipfile.ZipFile(str(args.out) + ".zip", "x", zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file():
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", str(args.out) + ".zip", flush=True)
    return 1 if summary["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
