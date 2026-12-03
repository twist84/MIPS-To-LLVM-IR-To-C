#!/usr/bin/env python3
"""Patched host-only IPO/PGO ablation against the accepted P6e.4d replay."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import sys
import zipfile

import launch_ps2_data_patch as launch
import replay_ps2_patch_optimization as replay
from replay_ee_graphics_profile import normalize
from run_gameplay_throughput import recording_script
from vu1_register_pilot import host_configuration, receipt as vu1_receipt, save_runner

PRIOR_SHA = "c89b78fe44584c961f0d46c9b4404c1cf0dacc3ef7c1ca1c71f9d86f7680f5ef"
POLICY = (1, 0, 0, 1, 0)
ORDER = ("control", "thinlto", "pgo", "pgo", "thinlto", "control")
IDLE_COUNTS = [1741293, 11200285691, 0]
HOST_PRIOR_SHA = "8b8c15798a55c006a892eece2150abd2649d3a5d9d9d81e112d9f38f0b27632d"
NATIVE_ORDER = ("control", "native", "native", "control")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha_bytes(data):
    return hashlib.sha256(data).hexdigest()


def trace_bytes(raw):
    lines = [line for line in raw.splitlines() if line.startswith(b"dispatch=")]
    require(bool(lines), "missing prior sampled trace")
    return {"samples": len(lines), "sha256": sha_bytes(b"\n".join(lines) + b"\n")}


def without_runner(receipt):
    return {key: value for key, value in receipt.items() if key != "runner_sha256"}


def comparable_environment(env):
    return {key: value for key, value in env.items()
            if key.startswith(("PS2_", "EE_WEBGPU_")) and key != "PS2_MEMCARD"}


def read_prior(path):
    require(replay.digest(path) == PRIOR_SHA, "P6e.4d archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P6e.4d archive CRC failure")
        summary = json.loads(archive.read("optimization-replay.json"))
        require(summary["schema"] == "ps2-patched-optimization-replay-v1" and
                summary["matrix"] == "idle-confirmation" and summary["observed_equivalence"] is True and
                summary["error"] is None and summary["max_dispatches"] == 40000000 and not summary["window"],
                "prior is not the accepted headless idle confirmation")
        auth = summary["authentication"]
        require(sha_bytes(archive.read("data-vsync.txt")) == auth["plan_sha256"], "prior data plan differs")
        reference = None
        runs = summary["runs"]
        require(len(runs) == len(replay.IDLE_CONFIRMATION_ARMS), "incomplete prior matrix")
        for row, (name, policy) in zip(runs, replay.IDLE_CONFIRMATION_ARMS, strict=True):
            require(row["name"] == name and row["policy"] == dict(zip(replay.FLAGS, policy)) and
                    row["returncode"] == 4 and row["error"] is None and
                    row["comparison"]["equivalent"] is True, "prior run receipt differs")
            raw = archive.read(name + "/report.json")
            report = json.loads(raw)
            stdout = archive.read(name + "/stdout.log")
            image = sha_bytes(archive.read(name + "/gs-webgpu.ppm"))
            trace = trace_bytes(stdout)
            patch = replay.patch_evidence(stdout.decode("utf-8", errors="replace"), report, auth, policy)
            require(sha_bytes(raw) == row["report_sha256"] and trace == row["trace"] and
                    image == row["image_sha256"] and patch == row["patch"] and
                    report["snapshot_kind"] == "stopped" and report["dispatches"] == 40000000,
                    "prior raw evidence differs")
            if policy[3]:
                require(row["idle_skip"] == IDLE_COUNTS, "prior idle charge differs")
                stderr = archive.read(name + "/stderr.log")
                match = re.findall(rb"EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)", stderr)
                require(len(match) == 1 and list(map(int, match[0])) == IDLE_COUNTS, "prior idle log differs")
            evidence = {"report": normalize(report), "trace": trace, "image": image, "patch": patch}
            if reference is None:
                reference = evidence
            require(replay.compare(reference, evidence)["equivalent"], "prior architectural parity failed")
    return summary, reference


def read_host_prior(path, prior, reference):
    """Revalidate the exact host ablation before reusing its training profile."""
    require(replay.digest(path) == HOST_PRIOR_SHA, "P6e.4e archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P6e.4e archive CRC failure")
        summary = json.loads(archive.read("host-pgo-replay.json"))
        require(summary["schema"] == "ps2-patched-host-pgo-v1" and summary["error"] is None and
                summary["prior_sha256"] == PRIOR_SHA and summary["observed_equivalence"] is True and
                summary["inputs"] == prior["inputs"] and
                summary["policy"] == dict(zip(replay.FLAGS, POLICY)) and
                summary["environment"] == comparable_environment(prior["environment"]) and
                summary["runner_dependencies"] == prior["runner_dependencies"],
                "P6e.4e receipt differs")
        auth = prior["authentication"]
        require(sha_bytes(archive.read("data-vsync.txt")) == auth["plan_sha256"], "host prior plan differs")
        require([r["arm"] for r in summary["runs"]] == list(ORDER), "host prior matrix differs")
        rows = [summary["training"], *summary["runs"]]
        for index, row in enumerate(rows):
            expected_name = "training" if index == 0 else f"{index:02d}-{row['arm']}"
            require(row["name"] == expected_name and row["training"] is (index == 0) and
                    row["policy"] == summary["policy"] and row["error"] is None and row["returncode"] == 4 and
                    row["runner_sha256"] == summary["runners"][row["arm"]]["sha256"],
                    "host prior execution identity differs")
            prefix = expected_name + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            stdout = archive.read(prefix + "stdout.log")
            trace = trace_bytes(stdout)
            image = sha_bytes(archive.read(prefix + "gs-webgpu.ppm"))
            patch = replay.patch_evidence(stdout.decode("utf-8", errors="replace"), report, auth, POLICY)
            require(sha_bytes(raw) == row["report_sha256"] and trace == row["trace"] and
                    image == row["image_sha256"] and patch == row["patch"] and
                    report["snapshot_kind"] == "stopped" and report["dispatches"] == 40000000,
                    "host prior raw evidence differs")
            stderr = archive.read(prefix + "stderr.log")
            idle = re.findall(rb"EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)", stderr)
            require(len(idle) == 1 and list(map(int, idle[0])) == row["idle_skip"] == IDLE_COUNTS,
                    "host prior idle evidence differs")
            evidence = {"report": normalize(report), "trace": trace, "image": image, "patch": patch}
            require(replay.compare(reference, evidence)["equivalent"], "host prior architectural gate failed")
        for label, ipo, mode in (("control", False, "OFF"), ("thinlto", True, "OFF"),
                                 ("generate", True, "GENERATE"), ("pgo", True, "USE")):
            log = archive.read(label + "-build.log")
            require((b"-flto=thin" in log) == ipo and
                    (b"-fprofile-instr-generate" in log) == (mode == "GENERATE") and
                    (b"-fprofile-instr-use=" in log) == (mode == "USE"), "host prior build flags differ")
        require(summarize(summary["runs"]) == summary["comparison"], "host prior comparison differs")
        require(set(summary["profile_sha256"]) == {"training.profraw", "training.profdata"},
                "host prior profile inventory differs")
        for name, digest in summary["profile_sha256"].items():
            require(sha_bytes(archive.read(name)) == digest, "host prior profile differs")
        profile = archive.read("training.profdata")
    return summary, profile


def summarize_native(rows):
    require([r["arm"] for r in rows] == list(NATIVE_ORDER) and
            all(r["comparison"]["equivalent"] for r in rows), "incomplete native comparison")
    result = {}
    for key, lower in (("wall_seconds", True), ("late_fields_per_second", False)):
        values = {arm: [r[key] for r in rows if r["arm"] == arm] for arm in ("control", "native")}
        require(all(x > 0 for pair in values.values() for x in pair), "invalid native timing")
        means = {arm: statistics.mean(pair) for arm, pair in values.items()}
        noise = {arm: abs(pair[0] - pair[1]) / means[arm] for arm, pair in values.items()}
        gain = means["control"] / means["native"] - 1 if lower else means["native"] / means["control"] - 1
        result[key] = {"values": values, "means": means, "repeat_variation": noise, "gain": gain,
                       "above_repeat_variation": gain > max(noise.values())}
    return result


def late_rate(path):
    rows = [(int(a), float(b), int(c)) for a, b, c in re.findall(
        rb"EE progress: dispatched=(\d+) pc=\S+ elapsed_ms=([\d.]+)[^\r\n]* fields=(\d+)",
        path.read_bytes()) if 35000000 <= int(a) <= 40000000]
    require(len(rows) > 1 and rows[0][0] == 35004416 and rows[-1][0] == 39993344,
            "late interval checkpoints missing")
    require(all(b[0] > a[0] and b[1] >= a[1] and b[2] >= a[2]
                for a, b in zip(rows, rows[1:])), "nonmonotonic late interval")
    elapsed = rows[-1][1] - rows[0][1]
    require(elapsed > 0 and rows[-1][2] - rows[0][2] == 112, "late guest field interval differs")
    return 112000 / elapsed


def summarize(rows):
    require([row["arm"] for row in rows] == list(ORDER), "incomplete host matrix")
    require(all(row["comparison"]["equivalent"] for row in rows), "host matrix diverged")
    result = {}
    for key, lower in (("wall_seconds", True), ("late_fields_per_second", False)):
        values = {arm: [row[key] for row in rows if row["arm"] == arm] for arm in set(ORDER)}
        require(all(x > 0 for pair in values.values() for x in pair), "invalid timing")
        means = {arm: statistics.mean(pair) for arm, pair in values.items()}
        noise = {arm: abs(pair[0] - pair[1]) / means[arm] for arm, pair in values.items()}
        result[key] = {"values": values, "means": means, "repeat_variation": noise, "gains": {}}
        for label, a, b in (("thinlto", "control", "thinlto"), ("pgo", "thinlto", "pgo"),
                            ("combined", "control", "pgo")):
            gain = means[a] / means[b] - 1 if lower else means[b] / means[a] - 1
            result[key]["gains"][label] = {"gain": gain, "above_repeat_variation": gain > max(noise[a], noise[b])}
    return result


def git_identity(root):
    def output(*args):
        return subprocess.check_output(["git", "-C", str(root), *args], text=True).strip()
    parent = output("rev-parse", "HEAD")
    pin = output("rev-parse", "HEAD:r5900")
    sub = subprocess.check_output(["git", "-C", str(root / "r5900"), "rev-parse", "HEAD"], text=True).strip()
    require(pin == sub, "R5900 differs from parent gitlink")
    subprocess.run(["git", "-C", str(root), "diff", "--quiet", "HEAD", "--"], check=True)
    subprocess.run(["git", "-C", str(root / "r5900"), "diff", "--quiet", "HEAD", "--"], check=True)
    return {"parent": parent, "r5900": sub}


def inventory_identity(path):
    data = vu1_receipt(path)
    names = ["vu1-static-receipt.json", "vu1-objects.cmake", "ir/table.ll"]
    ext = Path(data["programs"][0]["object"]).suffix
    objects = ["table" + ext, *[row["object"] for row in data["programs"]]]
    manifest = ("set(EE_VU1_AOT_OBJECTS\n" +
                "\n".join('    "${CMAKE_CURRENT_LIST_DIR}/' + name + '"' for name in objects) + "\n)\n")
    require((path.parent / "vu1-objects.cmake").read_text(encoding="utf-8") == manifest,
            "static manifest differs from authenticated object list")
    names.extend(objects)
    names.extend("ir/program_" + str(i) + ".ll" for i in range(len(data["programs"])))
    return {name: replay.digest(path.parent / name) for name in names}


def dependencies(runner):
    return {p.name: replay.digest(p) for p in sorted(runner.parent.glob("*.dll"))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for name in ("pair", "pair-patch-dir", "generation", "data-patch-dir", "disc-folder",
                 "memcard", "recording", "prior", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--native-prior", type=Path,
                        help="Accepted P6e.4e archive; isolate native VU1 targeting with its host profile")
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--rtc", type=int, required=True)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--timeout-seconds", type=int, default=600)
    args = parser.parse_args()
    args.max_dispatches, args.window = 40000000, False
    summary = {"schema": "ps2-patched-host-pgo-v1", "runs": [], "training": None,
               "performance_accepted": False, "error": None}
    created = False
    archive_files = []
    try:
        for key in ("elf", "pair", "pair_patch_dir", "generation", "data_patch_dir", "disc_folder",
                    "memcard", "recording", "prior", "build_dir"):
            setattr(args, key, getattr(args, key).resolve(strict=True))
        args.out = args.out.resolve()
        archive_path = Path(str(args.out) + ".zip")
        require(not archive_path.exists() and args.jobs > 0 and args.timeout_seconds > 0, "invalid output or limits")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        prior, reference = read_prior(args.prior)
        host_prior, retained_profile = (None, None)
        if args.native_prior:
            args.native_prior = args.native_prior.resolve(strict=True)
            host_prior, retained_profile = read_host_prior(args.native_prior, prior, reference)
            summary.update(schema="ps2-patched-native-vu1-v1", host_prior_sha256=HOST_PRIOR_SHA)
        require(args.memcard.stat().st_size == 8650752 and args.disc_folder.is_dir(), "invalid replay inputs")
        fixed = {key: replay.digest(getattr(args, key)) for key in ("memcard", "recording")}
        require(fixed == prior["inputs"], "recording or memory card differs from P6e.4d")
        pad = recording_script(args.recording.read_text(encoding="utf-8", errors="replace"))
        env = replay.replay_environment(args.memcard, pad, args.rtc)
        require(comparable_environment(env) == comparable_environment(prior["environment"]), "runtime policy differs")
        root = Path(__file__).resolve().parents[1]
        source = git_identity(root)
        isolated = args.out / "host-build"
        config, static = host_configuration(root, args.build_dir, isolated)
        inventory = inventory_identity(static)
        require(not any(re.search(r"-f(?:lto|profile-instr)|/LTCG|/GL(?:\s|$)", option)
                        for option in config if option.startswith(("-DCMAKE_C", "-DCMAKE_EXE_LINKER_FLAGS",
                                                                  "-DCMAKE_SHARED_LINKER_FLAGS"))),
                "active build has global IPO/PGO flags; cannot isolate host targets")
        compilers = [option.split("=", 1)[1] for option in config if option.startswith("-DCMAKE_CXX_COMPILER=")]
        require(len(compilers) == 1, "explicit Clang host compiler required")
        compiler = Path(compilers[0]).resolve(strict=True)
        profdata = compiler.with_name("llvm-profdata.exe" if os.name == "nt" else "llvm-profdata")
        versions = {name: subprocess.check_output([str(tool), "--version"], stderr=subprocess.STDOUT, text=True)
                    for name, tool in (("clang", compiler), ("llvm-profdata", profdata))}
        numbers = [re.search(r"(?i)\bversion\s+(\d+\.\d+\.\d+)", value) for value in versions.values()]
        require(all(numbers) and numbers[0][1] == numbers[1][1] and "clang" in versions["clang"].lower(),
                "matching GNU-style Clang and llvm-profdata required")
        config += ["-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF", "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=OFF",
                   "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(static.parent / "vu1-objects.cmake")]
        summary.update(prior_sha256=PRIOR_SHA, inputs=fixed, source=source, static_inventory=inventory,
                       static_manifest=str(static.parent / "vu1-objects.cmake"), tool_versions=versions,
                       tool_sha256={"compiler": replay.digest(compiler), "profdata": replay.digest(profdata)},
                       environment=comparable_environment(env), policy=dict(zip(replay.FLAGS, POLICY)),
                       runner_dependencies=prior["runner_dependencies"], build_commands={}, runners={},
                       disc_contents_hashed=False)
        plan_path = args.out / "data-vsync.txt"
        plan = None
        candidate_dir = None
        candidate_inventory = None

        def logged(command, name):
            path = args.out / (name + ".log")
            archive_files.append(path)
            with path.open("wb") as stream:
                subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT, check=True)

        def build(label, ipo, mode, profile=None, manifest=None):
            command = [*config, "-DEE_HOST_RUNTIME_IPO=" + ("ON" if ipo else "OFF"),
                       "-DEE_HOST_RUNTIME_PGO=" + mode, "-DEE_HOST_RUNTIME_PGO_DATA=" + (str(profile) if profile else "")]
            if manifest is not None:
                command = [item for item in command if not item.startswith("-DEE_VU1_AOT_STATIC_MANIFEST=")]
                command.append("-DEE_VU1_AOT_STATIC_MANIFEST=" + str(manifest))
            compile_command = ["cmake", "--build", str(isolated), "--config", "Release",
                               "--target", "ee_game_runner", "--parallel", str(args.jobs), "--verbose"]
            summary["build_commands"][label] = [command, compile_command]
            logged(command, label + "-configure")
            logged(compile_command, label + "-build")
            raw = (args.out / (label + "-build.log")).read_bytes()
            require((b"-flto=thin" in raw) == ipo, "unexpected host ThinLTO evidence")
            if manifest is None:
                require((b"-fprofile-instr-generate" in raw) == (mode == "GENERATE") and
                        (b"-fprofile-instr-use=" in raw) == (mode == "USE"), "unexpected PGO evidence")
            else:
                # PGO USE is a compile-only flag. A successful relink of
                # existing host objects need not print it again. Check the
                # retained profile configuration and exact host object hashes
                # (the latter immediately after this build).
                from vu1_register_pilot import cmake_cache
                cache = cmake_cache(isolated / "CMakeCache.txt")
                require(mode == "USE" and b"-fprofile-instr-generate" not in raw and
                        cache["EE_HOST_RUNTIME_PGO"][1] == "USE" and
                        Path(cache["EE_HOST_RUNTIME_PGO_DATA"][1]).resolve() == profile and
                        Path(cache["EE_VU1_AOT_STATIC_MANIFEST"][1]).resolve() == manifest,
                        "native relink configuration differs")
            runner = save_runner(isolated, args.out / ("runner-" + label))
            require(dependencies(runner) == prior["runner_dependencies"], "runner dependencies differ")
            summary["runners"][label] = {"sha256": replay.digest(runner), "path": str(runner)}
            return runner

        def check_inputs(runner, label):
            require(git_identity(root) == source and inventory_identity(static) == inventory and
                    {key: replay.digest(getattr(args, key)) for key in fixed} == fixed,
                    "source, static VU1 or workload changed")
            require(dependencies(runner) == prior["runner_dependencies"] and
                    replay.digest(runner) == summary["runners"][label]["sha256"], "runner identity changed")
            if candidate_dir is not None:
                from vu1_clz_experiment import inventory_hashes
                require(inventory_hashes(candidate_dir) == candidate_inventory, "native VU1 inventory changed")
            auth_args = (args.elf, args.pair, args.pair_patch_dir, args.generation,
                         args.data_patch_dir, args.group, runner, True)
            current_plan, auth = launch.authenticate(*auth_args)
            require(without_runner(auth) == without_runner(prior["authentication"]), "authenticated patch pair differs")
            return current_plan, auth

        def execute(label, name, runner, training=False, profile=None):
            nonlocal plan
            current_plan, auth = check_inputs(runner, label)
            if plan is None:
                plan = current_plan
                plan_path.write_bytes(plan)
                archive_files.append(plan_path)
            require(current_plan == plan and plan_path.read_bytes() == plan, "data plan changed")
            args.runner = runner
            execution_env = dict(env)
            if training:
                execution_env["LLVM_PROFILE_FILE"] = str(profile)
            print("Patched host replay:", name, flush=True)
            folder = args.out / name
            row, evidence = replay.run_arm(args, folder, plan_path, auth, execution_env, POLICY)
            archive_files.extend(path for path in folder.iterdir() if path.is_file())
            row.update(name=name, arm=label, runner_sha256=auth["runner_sha256"], training=training)
            row["comparison"] = replay.compare(reference, evidence) if evidence else {"equivalent": False}
            if evidence is not None:
                row["late_fields_per_second"] = late_rate(folder / "stderr.log")
            if training:
                summary["training"] = row
            else:
                summary["runs"].append(row)
            require(row["comparison"]["equivalent"] and row["idle_skip"] == IDLE_COUNTS,
                    name + ": exact P6e.4d gate failed")
            require(check_inputs(runner, label) == (plan, auth), "authenticated execution inputs changed")
            return row

        if host_prior is not None:
            from vu1_clz_experiment import native_target_inventory, inventory_hashes
            require(source["r5900"] == host_prior["source"]["r5900"] and
                    inventory == host_prior["static_inventory"] and
                    versions == host_prior["tool_versions"] and
                    summary["tool_sha256"] == host_prior["tool_sha256"],
                    "source, static inventory or toolchain differs from accepted host experiment")
            static_data = vu1_receipt(static)
            flags = static_data["compiler_flags"]
            require(flags == ["-O3", "-Wno-override-module"],
                    "native targeting requires the generic O3 LLVM VU1 inventory; current flags: " + repr(flags))
            require(not static_data.get("register_pilots") and not static_data.get("interpreter_only"),
                    "native targeting requires LLVM-only VU1 programs")
            clang = compiler.with_name("clang.exe" if os.name == "nt" else "clang")
            require(subprocess.check_output([str(clang), "--version"], text=True) == static_data["compiler"],
                    "VU1 compiler differs from original inventory")
            # Only copy authenticated files. The candidate is experimental,
            # not a published static inventory; never rewrite the original receipt.
            candidate_dir = args.out / "native-vu1-inventory"
            for name in inventory:
                target = candidate_dir / name
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(static.parent / name, target)
            require(inventory_hashes(candidate_dir) == inventory, "copied VU1 inventory differs")
            candidate_inventory, detail = native_target_inventory(
                clang, flags, static.parent, inventory, candidate_dir, args, env, archive_files)
            summary["native_target_inventory"] = detail
            summary["candidate_inventory_sha256"] = candidate_inventory
            profile = args.out / "training.profdata"
            profile.write_bytes(retained_profile)
            archive_files.append(profile)
            profile_hash = replay.digest(profile)
            require(profile_hash == host_prior["profile_sha256"]["training.profdata"],
                    "retained training profile differs")
            summary["profile_sha256"] = {profile.name: profile_hash}
            control = build("control", True, "USE", profile)
            def host_objects():
                return {p.relative_to(isolated).as_posix(): replay.digest(p)
                        for p in isolated.rglob("*.obj") if p.is_file()}
            host_before = host_objects()
            require(bool(host_before), "missing host object evidence")
            native = build("native", True, "USE", profile, candidate_dir / "vu1-objects.cmake")
            require(host_objects() == host_before, "native relink changed host objects")
            require(replay.digest(control) != replay.digest(native), "native runner unchanged")
            summary["host_object_sha256"] = host_before
            runners = {"control": control, "native": native}
            for index, label in enumerate(NATIVE_ORDER, 1):
                execute(label, f"{index:02d}-{label}", runners[label])
            require(replay.digest(profile) == profile_hash and
                    replay.digest(args.native_prior) == HOST_PRIOR_SHA and
                    host_objects() == host_before, "native experiment inputs changed")
            summary["comparison"] = summarize_native(summary["runs"])
        else:
            control = build("control", False, "OFF")
            thin = build("thinlto", True, "OFF")
            instrumented = build("generate", True, "GENERATE")
            raw, merged = args.out / "training.profraw", args.out / "training.profdata"
            execute("generate", "training", instrumented, True, raw)
            require(raw.is_file() and raw.stat().st_size > 0, "host profile missing")
            archive_files.append(raw)
            logged([str(profdata), "merge", "-o", str(merged), str(raw)], "profile-merge")
            archive_files.append(merged)
            logged([str(profdata), "show", "--counts", str(merged)], "profile-counts")
            counts = (args.out / "profile-counts.log").read_bytes()
            for pattern in (rb"Total functions:\s*([0-9]+)", rb"Maximum function count:\s*([0-9]+)"):
                match = re.search(pattern, counts)
                require(match and int(match[1]) > 0, "empty profile evidence")
            summary["profile_sha256"] = {p.name: replay.digest(p) for p in (raw, merged)}
            pgo = build("pgo", True, "USE", merged)
            require(len({row["sha256"] for row in summary["runners"].values()}) == 4, "host binaries not distinct")
            runners = {"control": control, "thinlto": thin, "pgo": pgo}
            for index, label in enumerate(ORDER, 1):
                execute(label, f"{index:02d}-{label}", runners[label])
            require(summary["profile_sha256"] == {p.name: replay.digest(p) for p in (raw, merged)},
                    "profile changed during comparison")
            require(replay.digest(args.prior) == PRIOR_SHA, "prior archive changed")
            summary["comparison"] = summarize(summary["runs"])
        require(replay.digest(args.prior) == PRIOR_SHA, "prior archive changed")
        summary["observed_equivalence"] = True
        # Retain the two-repeat evidence; no universal production speed claim.
        summary["performance_accepted"] = False
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        summary["error"] = str(error)
    finally:
        if created:
            path = args.out / "host-pgo-replay.json"
            path.write_text(json.dumps(summary, indent=2), encoding="utf-8")
            archive_files.append(path)
            with zipfile.ZipFile(archive_path, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
                for path in sorted(set(archive_files)):
                    if path.is_file():
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", archive_path, flush=True)
    if summary["error"]:
        print("Patched host replay refused:", summary["error"], file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
