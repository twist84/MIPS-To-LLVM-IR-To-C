#!/usr/bin/env python3
"""Isolated full EE IR PGO for both arms of an authenticated executable patch pair.

Train one DLL at a time, with the other arm using its matched Clang control.
Never merge profiles across the original/projected activation boundary.
The ordinary launcher and authenticated runtime pair are read-only.
"""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import zipfile

import ee_ir_pgo as guest
import launch_ps2_data_patch as launch
import replay_ps2_patch_host_pgo as host
import replay_ps2_patch_optimization as replay
import shared_ee_ir as ir
import run_game
from build_ps2_patch_objects import select_reusable
from refresh_ps2_patch_ir import native_identity
from replay_ee_graphics_profile import normalize
from run_gameplay_throughput import recording_script

NATIVE_PRIOR_SHA = "25e2e51ec670895c76c5ac6868b4952b5b22747f59319da4e33e394e361008f9"
ARMS = ("original", "projected")
ORDER = ("control", "pgo", "pgo", "control")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_native_prior(path, prior, host_prior, reference):
    require(replay.digest(path) == NATIVE_PRIOR_SHA, "P6e.4f archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P6e.4f CRC failure")
        summary = json.loads(archive.read("host-pgo-replay.json"))
        require(summary["schema"] == "ps2-patched-native-vu1-v1" and
                summary["error"] is None and summary["observed_equivalence"] is True and
                summary["prior_sha256"] == host.PRIOR_SHA and summary["host_prior_sha256"] == host.HOST_PRIOR_SHA,
                "P6e.4f receipt differs")
        for key in ("inputs", "policy", "environment", "runner_dependencies", "tool_sha256", "static_inventory"):
            require(summary[key] == host_prior[key], "native prior " + key + " differs")
        require(summary["source"]["r5900"] == host_prior["source"]["r5900"], "native prior source differs")
        original, candidate = summary["static_inventory"], summary["candidate_inventory_sha256"]
        require(original.keys() == candidate.keys() and
                {k for k in original if original[k] != candidate[k]} ==
                {f"program_{i}.obj" for i in range(55)}, "native object delta differs")
        detail = summary["native_target_inventory"]
        from vu1_clz_experiment import zen2_target_evidence
        require(detail["compiled_objects"] == 55 and
                detail["target_evidence"] == zen2_target_evidence(
                    archive.read("native-target.log").decode("utf-8", errors="replace")),
                "native target evidence differs")
        require(host.sha_bytes(archive.read("training.profdata")) ==
                summary["profile_sha256"]["training.profdata"] ==
                host_prior["profile_sha256"]["training.profdata"], "native retained profile differs")
        auth = prior["authentication"]
        require(host.sha_bytes(archive.read("data-vsync.txt")) == auth["plan_sha256"], "native data plan differs")
        require([row["arm"] for row in summary["runs"]] == list(host.NATIVE_ORDER), "native matrix differs")
        for index, row in enumerate(summary["runs"], 1):
            prefix = f"{index:02d}-{row['arm']}"
            require(row["name"] == prefix and row["returncode"] == 4 and row["error"] is None and
                    row["policy"] == summary["policy"] and
                    row["runner_sha256"] == summary["runners"][row["arm"]]["sha256"], "native run identity differs")
            raw = archive.read(prefix + "/report.json")
            report = json.loads(raw)
            stdout = archive.read(prefix + "/stdout.log")
            trace = host.trace_bytes(stdout)
            image = host.sha_bytes(archive.read(prefix + "/gs-webgpu.ppm"))
            patch = replay.patch_evidence(stdout.decode("utf-8", errors="replace"), report, auth, host.POLICY)
            evidence = {"report": normalize(report), "trace": trace, "image": image, "patch": patch}
            require(host.sha_bytes(raw) == row["report_sha256"] and trace == row["trace"] and
                    image == row["image_sha256"] and patch == row["patch"] and
                    report["dispatches"] == 40000000 and report["snapshot_kind"] == "stopped" and
                    replay.compare(reference, evidence)["equivalent"], "native prior raw evidence differs")
            matches = re.findall(rb"EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)",
                                 archive.read(prefix + "/stderr.log"))
            require(len(matches) == 1 and list(map(int, matches[0])) == row["idle_skip"] == host.IDLE_COUNTS,
                    "native prior idle evidence differs")
        require(host.summarize_native(summary["runs"]) == summary["comparison"], "native comparison differs")
    return summary


class MatchedGuestPgo(guest.GuestPgo):
    """Use the existing proven Clang pipeline with a matched PNACH inventory."""
    def __init__(self, args, arm, env, report, pair_record):
        if os.name != "nt" or arm not in ARMS:
            raise ValueError("matched guest PGO requires Windows COFF and a known patch arm")
        self.root = args.out / ("guest-pgo-" + arm)
        self.root.mkdir()
        self.env = dict(env)
        self.env.pop("LLVM_PROFILE_FILE", None)
        self.jobs = args.jobs
        self.full = True
        self.exercised = None
        self.data_dispatch = True
        self.library_name = launch.runtime.pub.LIB
        self.original = args.generation / arm / "objects"
        self.metadata_path = args.generation / arm / "ir" / "ee_functions.json"
        self.meta, self.manifest, functions, objects = guest.load_inputs(self.metadata_path, self.original)
        self.original_manifest_sha256 = replay.digest(self.original / "objects.json")
        row = report["arms"][arm]
        target = report["native"]["target"]
        require(report["native"]["complete"] is True and report["native"]["sample_unchanged"] is None and
                target == pair_record["inputs"]["target"] == native_identity(pair_record["inputs"]["opt"]) and
                self.original_manifest_sha256 == report["native"]["manifest_sha256"][arm] and
                replay.digest(self.metadata_path) == row["metadata_sha256"] ==
                pair_record["inputs"]["arms"][arm]["metadata_sha256"] and
                row["modules"] == len(functions) and
                not row["coverage"]["missing_dispatch_entries"] and not row["coverage"]["missing_production_block_pcs"],
                "matched native inventory differs: " + arm)
        require(self.metadata_path.read_bytes() == (args.pair / arm / "ee_functions.json").read_bytes(),
                "pair metadata differs: " + arm)
        hashes = run_game.hash_ir_modules(self.metadata_path.parent, self.meta["functions"], require_owned_directory=True)
        require(hashes == row["ir_sha256"], "matched IR differs: " + arm)
        records, misses = select_reusable(self.manifest, hashes, hashes, self.original, target)
        require(not misses and len(records) == len(functions), "matched object inventory differs: " + arm)
        self.records = records
        self.paths = {Path(fn["ir_path"]).name: path for fn, path in zip(functions, objects, strict=True)}
        self.symbols = {Path(fn["ir_path"]).name: fn["host_symbol"] for fn in functions}
        self.cxx = Path(guest.select_native_link_compiler()).resolve()
        self.clang = self.cxx.with_name("clang.exe")
        self.profdata = self.cxx.with_name("llvm-profdata.exe")
        self.nm = self.cxx.with_name("llvm-nm.exe")
        tools = {"clang": self.clang, "clang++": self.cxx, "llvm-profdata": self.profdata, "llvm-nm": self.nm}
        versions = {name: subprocess.check_output([str(tool), "--version"], env=self.env,
                    stderr=subprocess.STDOUT).decode("utf-8", errors="replace") for name, tool in tools.items()}
        numbers = [re.search(r"(?i)\bversion\s+(\d+\.\d+\.\d+)", value) for value in versions.values()]
        require(all(numbers) and len({match[1] for match in numbers}) == 1 and
                "windows" in versions["clang"].lower(), "matching Windows LLVM tools required")
        native = self.manifest["native_target"]
        self.flags = ["-target", self.manifest["target_triple"]]
        if native is not None:
            self.flags.append("-march=" + native["cpu"])
        self.flags += ["-O2", "-Werror=profile-instr-out-of-date"]
        self.selected, self.source_hashes, self.public_symbols = {}, {}, {}
        source_dir = self.root / "ir"
        source_dir.mkdir()
        import llvmlite.binding as llvm
        import patch_cache_store
        storage = patch_cache_store.View(self.metadata_path.parent)
        storage.validate(hashes)
        for index, (name, digest) in enumerate(sorted(hashes.items()), 1):
            path = storage.resolve(name, digest)
            raw = path.read_bytes()
            require(host.sha_bytes(raw) == digest, "IR changed during staging: " + name)
            with llvm.create_context() as context, llvm.parse_assembly(
                    raw.decode("utf-8"), context=context) as module:
                module.verify()
                public = sorted(fn.name for fn in module.functions
                                if not fn.is_declaration and fn.linkage == llvm.Linkage.external)
            require(self.symbols[name] in public, "guest entry missing: " + name)
            self.public_symbols[name] = public
            staged = source_dir / name
            staged.write_bytes(guest.stage_identity(raw, name))
            self.selected[name] = staged
            self.source_hashes[str(path)] = digest
            if index % 256 == 0 or index == len(hashes):
                print(f"{arm} PGO source {index}/{len(hashes)}", flush=True)
        self.receipt = {"production_cache_compatible": False, "full_inventory": True,
                        "arm": arm, "generation": report["key"], "original_manifest_sha256": self.original_manifest_sha256,
                        "source_sha256": self.source_hashes, "metadata_sha256": row["metadata_sha256"],
                        "staged_ir_sha256": {name: replay.digest(path) for name, path in self.selected.items()},
                        "compiler_flags": self.flags, "tool_versions": versions,
                        "tool_sha256": {name: replay.digest(tool) for name, tool in tools.items()},
                        "original_native_target": native, "data_dispatch": True, "builds": {}}
        self.save_receipt()


def choose_libraries(control, training, instrumented_arm):
    require(set(control) == set(training) == set(ARMS) and instrumented_arm in ARMS, "invalid training arms")
    return tuple(training[arm] if arm == instrumented_arm else control[arm] for arm in ARMS)


def summarize(rows):
    require([r["arm"] for r in rows] == list(ORDER) and
            all(r["comparison"]["equivalent"] for r in rows), "incomplete guest PGO comparison")
    result = {}
    for key, lower in (("wall_seconds", True), ("late_fields_per_second", False)):
        values = {arm: [r[key] for r in rows if r["arm"] == arm] for arm in ("control", "pgo")}
        require(all(x > 0 for pair in values.values() for x in pair), "invalid guest PGO timing")
        means = {arm: statistics.mean(pair) for arm, pair in values.items()}
        noise = {arm: abs(pair[0] - pair[1]) / means[arm] for arm, pair in values.items()}
        gain = means["control"] / means["pgo"] - 1 if lower else means["pgo"] / means["control"] - 1
        result[key] = {"values": values, "means": means, "repeat_variation": noise,
                       "gain": gain, "above_repeat_variation": gain > max(noise.values())}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for name in ("pair", "pair-patch-dir", "generation", "data-patch-dir", "disc-folder", "memcard",
                 "recording", "prior", "host-prior", "native-prior", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--rtc", type=int, required=True)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--timeout-seconds", type=int, default=600)
    args = parser.parse_args()
    args.max_dispatches, args.window = 40000000, False
    summary = {"schema": "ps2-patched-guest-ir-pgo-v1", "runs": [], "training": [],
               "baseline": None, "error": None, "performance_accepted": False}
    created = False
    stages = {}
    try:
        for key in ("elf", "pair", "pair_patch_dir", "generation", "data_patch_dir", "disc_folder",
                    "memcard", "recording", "prior", "host_prior", "native_prior"):
            setattr(args, key, getattr(args, key).resolve(strict=True))
        args.out = args.out.resolve()
        archive_path = Path(str(args.out) + ".zip")
        require(not archive_path.exists() and 1 <= args.jobs <= 32 and args.timeout_seconds > 0, "invalid output or limits")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        prior, reference = host.read_prior(args.prior)
        host_prior, _ = host.read_host_prior(args.host_prior, prior, reference)
        native = read_native_prior(args.native_prior, prior, host_prior, reference)
        args.runner = (args.native_prior.with_suffix("") / "runner-native" / "ee_game_runner.exe").resolve(strict=True)
        root = Path(__file__).resolve().parents[1]
        source = host.git_identity(root)
        require(source["r5900"] == native["source"]["r5900"], "native runner source pin differs")
        fixed = {key: replay.digest(getattr(args, key)) for key in ("memcard", "recording")}
        require(fixed == prior["inputs"] and args.memcard.stat().st_size == 8650752 and args.disc_folder.is_dir(),
                "workload differs")
        pad = recording_script(args.recording.read_text(encoding="utf-8", errors="replace"))
        env = replay.replay_environment(args.memcard, pad, args.rtc)
        require(host.comparable_environment(env) == native["environment"], "replay environment differs")
        auth_args = (args.elf, args.pair, args.pair_patch_dir, args.generation,
                     args.data_patch_dir, args.group, args.runner, True)
        plan, auth = launch.authenticate(*auth_args)
        require(host.without_runner(auth) == host.without_runner(prior["authentication"]) and
                auth["runner_sha256"] == native["runners"]["native"]["sha256"], "pair or retained runner differs")
        require(host.dependencies(args.runner) == native["runner_dependencies"], "retained runner dependencies differ")
        plan_path = args.out / "data-vsync.txt"
        plan_path.write_bytes(plan)
        pair_record = launch.runtime.validate_pair(args.pair, args.elf, args.pair_patch_dir, runtime=True)
        report_path = args.generation / "matched-comparison.json"
        report = ir.read_json(report_path)
        require(replay.digest(report_path) == pair_record["inputs"]["comparison_sha256"] and
                report["key"] == pair_record["inputs"]["generation"] and
                report["schema"] == "ps2-matched-patch-ir-v1" and report["complete"] is True,
                "matched comparison differs")
        summary.update(prior_sha256=host.PRIOR_SHA, host_prior_sha256=host.HOST_PRIOR_SHA,
                       native_prior_sha256=NATIVE_PRIOR_SHA, source=source, inputs=fixed,
                       authentication=auth, environment=host.comparable_environment(env),
                       policy=dict(zip(replay.FLAGS, host.POLICY)), runner_dependencies=native["runner_dependencies"],
                       disc_contents_hashed=False)
        control, training, pgo = {}, {}, {}

        def check_inputs():
            require(host.git_identity(root) == source and launch.authenticate(*auth_args) == (plan, auth) and
                    plan_path.read_bytes() == plan and
                    {key: replay.digest(getattr(args, key)) for key in fixed} == fixed and
                    host.dependencies(args.runner) == native["runner_dependencies"] and
                    replay.digest(report_path) == pair_record["inputs"]["comparison_sha256"],
                    "authenticated experiment inputs changed")

        def execute(name, label, modes, libraries, raw=None, instrumented_arm=None):
            check_inputs()
            hashes = {arm: replay.digest(path) for arm, path in zip(ARMS, libraries, strict=True)}
            for arm, mode in zip(ARMS, modes, strict=True):
                require(hashes[arm] == stages[arm].receipt["builds"][mode]["library_sha256"],
                        "experimental DLL differs")
            execution_env = dict(env)
            if raw is not None:
                execution_env["LLVM_PROFILE_FILE"] = str(raw)
            print("Patched guest PGO replay:", name, flush=True)
            folder = args.out / name
            row, evidence = replay.run_arm(args, folder, plan_path, auth, execution_env,
                                           host.POLICY, experimental_libraries=libraries)
            row.update(name=name, arm=label, library_modes=dict(zip(ARMS, modes)),
                       library_sha256=hashes, instrumented_arm=instrumented_arm)
            row["comparison"] = replay.compare(reference, evidence) if evidence else {"equivalent": False}
            if label == "baseline":
                summary["baseline"] = row
            elif label == "training":
                summary["training"].append(row)
            else:
                summary["runs"].append(row)
            require(row["comparison"]["equivalent"] and row["idle_skip"] == host.IDLE_COUNTS,
                    name + ": exact P6e.4d architectural gate failed")
            row["late_fields_per_second"] = host.late_rate(folder / "stderr.log")
            require(hashes == {arm: replay.digest(path) for arm, path in zip(ARMS, libraries, strict=True)},
                    "experimental DLL changed during execution")
            check_inputs()

        for arm in ARMS:
            stages[arm] = MatchedGuestPgo(args, arm, env, report, pair_record)
            require(stages[arm].receipt["tool_sha256"]["clang++"] == native["tool_sha256"]["compiler"] and
                    stages[arm].receipt["tool_sha256"]["llvm-profdata"] == native["tool_sha256"]["profdata"],
                    "guest compiler differs from host experiment")
            if arm == "original":
                stages[arm].preflight()
            control[arm] = stages[arm].build("control")
        execute("baseline", "baseline", ("control", "control"), tuple(control[a] for a in ARMS))
        for arm in ARMS:
            stage = stages[arm]
            training[arm] = stage.build("generate")
            raw = stage.root / "gameplay.profraw"
            # Only this arm is instrumented, even though both DLLs are
            # loaded in the process. Separate files avoid profile collisions.
            libraries = choose_libraries(control, {name: training.get(name, control[name]) for name in ARMS}, arm)
            modes = tuple("generate" if name == arm else "control" for name in ARMS)
            execute("training-" + arm, "training", modes, libraries, raw, arm)
            merged = stage.finish_profile(raw)
            pgo[arm] = stage.build("use", merged)
            stage.verify()
        for index, label in enumerate(ORDER, 1):
            mode = "control" if label == "control" else "use"
            libraries = control if label == "control" else pgo
            execute(f"{index:02d}-{label}", label, (mode, mode), tuple(libraries[a] for a in ARMS))
        for stage in stages.values():
            stage.verify()
        check_inputs()
        require(replay.digest(args.prior) == host.PRIOR_SHA and replay.digest(args.host_prior) == host.HOST_PRIOR_SHA and
                replay.digest(args.native_prior) == NATIVE_PRIOR_SHA, "prior archive changed")
        summary["comparison"] = summarize(summary["runs"])
        summary["observed_equivalence"] = True
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        summary["error"] = str(error)
    finally:
        if created:
            summary["guest_pgo"] = {arm: stage.receipt for arm, stage in stages.items()}
            (args.out / "guest-pgo-replay.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
            with zipfile.ZipFile(archive_path, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
                # Preserve receipts, raw profiles, reports and nonempty
                # diagnostics; never package proprietary IR, objects or DLLs.
                for path in sorted(args.out.rglob("*")):
                    if path.is_file() and (path.suffix in (".json", ".profraw", ".profdata", ".ppm", ".txt") or
                                           path.suffix == ".log" and path.stat().st_size):
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", archive_path, flush=True)
    if summary["error"]:
        print("Patched guest replay refused:", summary["error"], file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
