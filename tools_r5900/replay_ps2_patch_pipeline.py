#!/usr/bin/env python3
"""Compare the retained full guest PGO pair with the authenticated production pair.

No compilation or publication. Both configurations use the same accepted
native VU1 / host PGO runner and fixed patched idle-skip policy.
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import zipfile

import launch_ps2_data_patch as launch
import replay_ps2_patch_host_pgo as host
import replay_ps2_patch_guest_pgo as guest
import replay_ps2_patch_optimization as replay
from replay_ee_graphics_profile import normalize
from run_gameplay_throughput import recording_script

GUEST_PRIOR_SHA = "9de77d51095cf7d2d625159f47fbb086463d443c08de42d5c05dfb733dec067f"
ARMS = ("original", "projected")
ORDER = guest.ORDER
require = guest.require


def read_guest_prior(path, prior, native, reference):
    require(replay.digest(path) == GUEST_PRIOR_SHA, "P6e.4g archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P6e.4g archive CRC failure")
        summary = json.loads(archive.read("guest-pgo-replay.json"))
        require(summary["schema"] == "ps2-patched-guest-ir-pgo-v1" and
                summary["error"] is None and summary["observed_equivalence"] is True and
                summary["prior_sha256"] == host.PRIOR_SHA and
                summary["host_prior_sha256"] == host.HOST_PRIOR_SHA and
                summary["native_prior_sha256"] == guest.NATIVE_PRIOR_SHA,
                "P6e.4g receipt differs")
        for key in ("inputs", "policy", "environment", "runner_dependencies"):
            require(summary[key] == native[key], "guest prior " + key + " differs")
        auth = summary["authentication"]
        require(host.without_runner(auth) == host.without_runner(prior["authentication"]) and
                auth["runner_sha256"] == native["runners"]["native"]["sha256"] and
                summary["source"]["r5900"] == native["source"]["r5900"] and
                host.sha_bytes(archive.read("data-vsync.txt")) == auth["plan_sha256"],
                "guest prior pair or runner differs")
        stages = summary["guest_pgo"]
        require(set(stages) == set(ARMS), "guest prior arm inventory differs")
        for arm in ARMS:
            stage = stages[arm]
            prefix = "guest-pgo-" + arm + "/"
            require(stage == json.loads(archive.read(prefix + "receipt.json")) and
                    stage["arm"] == arm and stage["full_inventory"] is True and
                    stage["data_dispatch"] is True and stage["production_cache_compatible"] is False,
                    "guest prior stage receipt differs")
            for filename, key in (("gameplay.profraw", "raw_sha256"), ("gameplay.profdata", "merged_sha256")):
                require(host.sha_bytes(archive.read(prefix + filename)) == stage["training_profile"][key],
                        "guest prior profile differs")
            metadata = archive.read(prefix + "control/ee_functions.json")
            metadata_key = "metadata_sha256" if arm == "original" else "projected_metadata_sha256"
            expected_metadata = (auth["ownership"][metadata_key] if arm == "original" else auth[metadata_key])
            require(host.sha_bytes(metadata) == stage["metadata_sha256"] == expected_metadata,
                    "guest prior metadata differs")
            symbols = {Path(fn["ir_path"]).name: fn["host_symbol"]
                       for fn in json.loads(metadata)["functions"]}
            control = stage["builds"]["control"]["selected_objects"]
            generated = stage["builds"]["generate"]["selected_objects"]
            optimized = stage["builds"]["use"]["selected_objects"]
            coverage = stage["profile_coverage"]
            require(set(control) == set(generated) == set(symbols) == set(stage["staged_ir_sha256"]) and
                    set(optimized) == set(coverage["exercised_module_names"]) and
                    len(optimized) == coverage["exercised_modules"] and
                    len(control) == coverage["instrumented_modules"] and
                    len(control) - len(optimized) == coverage["unexercised_modules"] and
                    stage["builds"]["use"]["unchanged_object_source"] == "matched-clang-control",
                    "guest prior object coverage differs")
            counts = archive.read(prefix + "counts.log")
            require(b"Instrumentation level: IR" in counts and
                    guest.guest.exercised_guest_modules(counts, symbols) == coverage["exercised_module_names"],
                    "guest prior raw profile counts differ")
            for mode, selected in (("control", control), ("generate", generated), ("use", optimized)):
                build = stage["builds"][mode]
                directory = prefix + mode + "/"
                link = json.loads(archive.read(directory + "game-translated.dll.link.json"))
                manifest = json.loads(archive.read(directory + "objects/objects.json"))
                rows = {Path(row["input"]).name: row for row in manifest["objects"]}
                require(archive.read(directory + "ee_functions.json") == metadata and
                        link["complete"] is True and link["library_sha256"] == build["library_sha256"] and
                        link["function_count"] == link["object_count"] == len(control) and
                        manifest["experimental_mixed_pipeline"] == "clang-ir-pgo-" + mode and
                        manifest["production_cache_compatible"] is False and set(rows) == set(control) and
                        len(manifest["objects"]) == len(rows), "guest prior link inventory differs")
                for name, row in rows.items():
                    expected = selected.get(name, control[name])
                    require(all(row[key] == expected[key] for key in
                                ("sha256", "size_bytes", "ir_sha256", "defined_symbols")) and
                            row["defined_symbols"] == control[name]["defined_symbols"] and
                            row["ir_sha256"] == control[name]["ir_sha256"],
                            "guest prior object receipt differs: " + name)
        rows = [summary["baseline"], *summary["training"], *summary["runs"]]
        expected_modes = [("baseline", "baseline", ("control", "control")),
                          ("training-original", "training", ("generate", "control")),
                          ("training-projected", "training", ("control", "generate")),
                          ("01-control", "control", ("control", "control")),
                          ("02-pgo", "pgo", ("use", "use")),
                          ("03-pgo", "pgo", ("use", "use")),
                          ("04-control", "control", ("control", "control"))]
        require(len(rows) == len(expected_modes), "guest prior run inventory differs")
        for row, (name, label, modes) in zip(rows, expected_modes, strict=True):
            require(row["name"] == name and row["arm"] == label and row["error"] is None and
                    row["returncode"] == 4 and row["policy"] == summary["policy"] and
                    row["library_modes"] == dict(zip(ARMS, modes)) and
                    row["library_sha256"] == {arm: stages[arm]["builds"][mode]["library_sha256"]
                                             for arm, mode in zip(ARMS, modes)}, "guest prior run identity differs")
            raw = archive.read(name + "/report.json")
            report = json.loads(raw)
            stdout = archive.read(name + "/stdout.log")
            trace = host.trace_bytes(stdout)
            image = host.sha_bytes(archive.read(name + "/gs-webgpu.ppm"))
            patch = replay.patch_evidence(stdout.decode("utf-8", errors="replace"), report, auth, host.POLICY)
            evidence = {"report": normalize(report), "trace": trace, "image": image, "patch": patch}
            require(host.sha_bytes(raw) == row["report_sha256"] and trace == row["trace"] and
                    image == row["image_sha256"] and patch == row["patch"] and
                    report["dispatches"] == 40000000 and report["snapshot_kind"] == "stopped" and
                    replay.compare(reference, evidence)["equivalent"], "guest prior raw evidence differs")
            idle = re.findall(rb"EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)",
                              archive.read(name + "/stderr.log"))
            require(len(idle) == 1 and list(map(int, idle[0])) == row["idle_skip"] == host.IDLE_COUNTS,
                    "guest prior idle evidence differs")
        require(guest.summarize(summary["runs"]) == summary["comparison"], "guest prior comparison differs")
    return summary


def retained_libraries(directory, summary):
    libraries = []
    for arm in ARMS:
        path = directory / ("guest-pgo-" + arm) / "use" / "game-translated.dll"
        build = summary["guest_pgo"][arm]["builds"]["use"]
        require(path.resolve(strict=True) == path and path.is_file() and
                path.stat().st_size == build["library_bytes"] and
                replay.digest(path) == build["library_sha256"],
                "retained PGO library differs: " + arm)
        libraries.append(path)
    return tuple(libraries)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for name in ("pair", "pair-patch-dir", "generation", "data-patch-dir", "disc-folder",
                 "memcard", "recording", "prior", "host-prior", "native-prior", "guest-prior", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--rtc", type=int, required=True)
    parser.add_argument("--timeout-seconds", type=int, default=600)
    args = parser.parse_args()
    args.max_dispatches, args.window = 40000000, False
    summary = {"schema": "ps2-patched-pipeline-replay-v1", "runs": [], "error": None,
               "performance_accepted": False}
    created = False
    try:
        for key in ("elf", "pair", "pair_patch_dir", "generation", "data_patch_dir", "disc_folder",
                    "memcard", "recording", "prior", "host_prior", "native_prior", "guest_prior"):
            setattr(args, key, getattr(args, key).resolve(strict=True))
        args.out = args.out.resolve()
        archive_path = Path(str(args.out) + ".zip")
        require(not archive_path.exists() and args.timeout_seconds > 0, "invalid output or limit")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        prior, reference = host.read_prior(args.prior)
        host_prior, _ = host.read_host_prior(args.host_prior, prior, reference)
        native = guest.read_native_prior(args.native_prior, prior, host_prior, reference)
        accepted = read_guest_prior(args.guest_prior, prior, native, reference)
        root = Path(__file__).resolve().parents[1]
        source = host.git_identity(root)
        require(source["r5900"] == accepted["source"]["r5900"], "R5900 source pin differs")
        args.runner = (args.native_prior.with_suffix("") / "runner-native" / "ee_game_runner.exe").resolve(strict=True)
        pgo = retained_libraries(args.guest_prior.with_suffix(""), accepted)
        control = tuple(args.pair / arm / launch.runtime.pub.LIB for arm in ARMS)
        fixed = {key: replay.digest(getattr(args, key)) for key in ("memcard", "recording")}
        require(fixed == accepted["inputs"] and args.memcard.stat().st_size == 8650752 and args.disc_folder.is_dir(),
                "workload differs")
        pad = recording_script(args.recording.read_text(encoding="utf-8", errors="replace"))
        env = replay.replay_environment(args.memcard, pad, args.rtc)
        require(host.comparable_environment(env) == accepted["environment"], "runtime policy differs")
        auth_args = (args.elf, args.pair, args.pair_patch_dir, args.generation,
                     args.data_patch_dir, args.group, args.runner, True)
        plan, auth = launch.authenticate(*auth_args)
        require(auth == accepted["authentication"] and
                host.dependencies(args.runner) == accepted["runner_dependencies"], "retained runtime differs")
        plan_path = args.out / "data-vsync.txt"
        plan_path.write_bytes(plan)
        frozen = {"control": dict(zip(ARMS, map(replay.digest, control))),
                  "pgo": dict(zip(ARMS, map(replay.digest, pgo)))}
        require(frozen["control"] == {"original": auth["library_sha256"],
                                      "projected": auth["projected_library_sha256"]},
                "control library identity differs")
        summary.update(source=source, inputs=fixed, authentication=auth,
                       environment=host.comparable_environment(env), policy=dict(zip(replay.FLAGS, host.POLICY)),
                       runner_dependencies=accepted["runner_dependencies"], library_sha256=frozen,
                       prior_sha256=host.PRIOR_SHA, host_prior_sha256=host.HOST_PRIOR_SHA,
                       native_prior_sha256=guest.NATIVE_PRIOR_SHA, guest_prior_sha256=GUEST_PRIOR_SHA,
                       disc_contents_hashed=False)

        def check_inputs():
            require(host.git_identity(root) == source and launch.authenticate(*auth_args) == (plan, auth) and
                    plan_path.read_bytes() == plan and
                    {key: replay.digest(getattr(args, key)) for key in fixed} == fixed and
                    host.dependencies(args.runner) == accepted["runner_dependencies"] and
                    retained_libraries(args.guest_prior.with_suffix(""), accepted) == pgo,
                    "authenticated experiment inputs changed")
        for index, arm in enumerate(ORDER, 1):
            check_inputs()
            name = f"{index:02d}-{arm}"
            print("Patched retained pipeline replay:", name, flush=True)
            folder = args.out / name
            row, evidence = replay.run_arm(args, folder, plan_path, auth, env, host.POLICY,
                                           experimental_libraries=pgo if arm == "pgo" else None)
            row.update(name=name, arm=arm, library_sha256=frozen[arm])
            row["comparison"] = replay.compare(reference, evidence) if evidence else {"equivalent": False}
            summary["runs"].append(row)
            require(row["comparison"]["equivalent"] and row["idle_skip"] == host.IDLE_COUNTS,
                    name + ": exact P6e.4d gate failed")
            row["late_fields_per_second"] = host.late_rate(folder / "stderr.log")
            check_inputs()
        require(replay.digest(args.prior) == host.PRIOR_SHA and replay.digest(args.host_prior) == host.HOST_PRIOR_SHA and
                replay.digest(args.native_prior) == guest.NATIVE_PRIOR_SHA and
                replay.digest(args.guest_prior) == GUEST_PRIOR_SHA, "prior archive changed")
        summary["comparison"] = guest.summarize(summary["runs"])
        summary["observed_equivalence"] = True
        # This is a fixed-workload selection gate, not general production approval.
        summary["candidate_above_repeat_variation"] = all(
            metric["above_repeat_variation"] for metric in summary["comparison"].values())
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        summary["error"] = str(error)
    finally:
        if created:
            (args.out / "pipeline-replay.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
            with zipfile.ZipFile(archive_path, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file():
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", archive_path, flush=True)
    if summary["error"]:
        print("Patched pipeline replay refused:", summary["error"], file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
