#!/usr/bin/env python3
"""P47: refresh runner-side and native-PC attribution on accepted P40 objects."""
import argparse
import csv
import io
import hashlib
import json
from pathlib import Path
import zipfile

from replay_vif1_join_attribution import (
    P40_SHA, require, raw_trace, inventory_hashes, reconcile_batched_worker,
)
from replay_vu1_native_hot_capture import P43_SHA, TRANSPORT, authenticate_p43, verify_runner_identity
from replay_vu1_helper_benchmark import parse_benchmark, P45_SHA, P44_SHA
from replay_ee_dedup_experiment import replay_environment, run_one, sha
from replay_ee_graphics_profile import normalize, extract_profile
from run_gameplay_throughput import recording_script, validate_gameplay
from ee_fastmem_evidence import fastmem_environment
from ee_host_guest_pgo import worker_profile_diagnostic

P46_SHA = "80c768d5dda343d3377c79f376db3cec1392b8eeed9a1a20e374b0c67a1b660e"
PC_COUNTERS = ("calls", "dispatches", "instructions", "idle_charged",
               "native_boundary_ns", "nested_ns")


def authenticate_p46(path):
    require(sha(path) == P46_SHA, "P46 archive identity differs")
    with zipfile.ZipFile(path) as z:
        require(z.testzip() is None, "P46 CRC failure")
        receipt = json.loads(z.read("helper-benchmark.json"))
        require(receipt["schema"] == "ps2-vu1-helper-microbenchmark-v1" and
                receipt["diagnostic_only"] is True and receipt["error"] is None and
                receipt["p44_sha256"] == P44_SHA and receipt["p45_sha256"] == P45_SHA and
                parse_benchmark(z.read("benchmark.csv").decode("ascii")) == receipt["runs"],
                "P46 benchmark receipt differs")
        for variant in ("original", "signed", "narrow", "boolean"):
            name = variant + ".obj"
            require(hashlib.sha256(z.read(name)).hexdigest() == receipt["object_sha256"][name],
                    "P46 object differs")
            if variant != "original":
                for opt in (0, 3):
                    require(z.read(f"{variant}-probe-O{opt}-run.log").strip() ==
                            b"4195072 row, 4194304 delta, 4194304 mul lanes exact",
                            "P46 probe differs")
    return {"archive_sha256": P46_SHA, "timed_records": 48, "promoted": False}


def rank_pc_csv(raw):
    rows, seen = [], set()
    reader = csv.DictReader(io.StringIO(raw.decode("utf-8-sig")))
    require(reader.fieldnames is not None and {"pc", *PC_COUNTERS} <= set(reader.fieldnames),
            "missing EE PC profile columns")
    for row in reader:
        pc = int(row["pc"], 0)
        counters = {k: int(row[k]) for k in PC_COUNTERS}
        require(pc not in seen and 0 <= pc <= 0xffffffff and counters["calls"] > 0 and
                min(counters.values()) >= 0 and counters["idle_charged"] <= counters["instructions"] and
                counters["nested_ns"] <= counters["native_boundary_ns"], "invalid EE PC profile row")
        seen.add(pc)
        rows.append(dict(counters, pc=pc, exclusive_ns=counters["native_boundary_ns"] - counters["nested_ns"]))
    require(bool(rows) and sum(r["exclusive_ns"] for r in rows) > 0, "empty EE PC profile")
    total = sum(r["exclusive_ns"] for r in rows)
    for row in rows:
        row["time_share"] = row["exclusive_ns"] / total
    return {"rows": len(rows), "total_exclusive_ns": total,
            "top_by_exclusive": sorted(rows, key=lambda r: (-r["exclusive_ns"], r["pc"]))[:50],
            "top_by_calls": sorted(rows, key=lambda r: (-r["calls"], r["pc"]))[:50]}


def rank_scopes(profile):
    subsystems = profile["subsystems"]
    wall = profile["wall_ns"]
    require(wall > 0 and sum(r["exclusive_ns"] for r in subsystems.values()) == profile["covered_ns"] and
            profile["covered_ns"] + profile["uninstrumented_ns"] == wall,
            "runner scope accounting differs")
    return sorted((dict(row, scope=name, wall_share=row["exclusive_ns"] / wall)
                   for name, row in subsystems.items()), key=lambda r: (-r["exclusive_ns"], r["scope"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p40", "p43", "p46", "elf", "disc", "recording", "ee-library", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    a = parser.parse_args()
    for key, value in vars(a).items():
        setattr(a, key, value.resolve())
    root = Path(__file__).resolve().parents[1]
    archive_path = a.out.with_suffix(".zip")
    require(not a.out.exists() and not archive_path.exists(), "choose a fresh output directory")
    a.out.mkdir(parents=True)
    summary = dict(schema="ps2-native-ee-attribution-v1", diagnostic_only=True,
                   saved_runner_only=True, host_pgo_retrained=False, error=None,
                   observed_equivalence=False, runs=[])
    archived = []
    try:
        summary["p46_revalidation"] = authenticate_p46(a.p46)
        reference = a.out / "p22-reference"
        audit = authenticate_p43(a.p43, reference)
        archived.extend(reference.iterdir())
        require(sha(a.p40) == P40_SHA, "P40 archive SHA differs")
        with zipfile.ZipFile(a.p40) as prior:
            require(prior.testzip() is None, "P40 CRC failure")
            p40 = json.loads(prior.read("join-attribution.json"))
        hashes = p40["native_target_build"]["candidate_inventory_sha256"]
        require(p40["comparison"]["all_groups_above_noise"] and
                hashes == audit["alignment_inventory"]["control_inventory_sha256"],
                "P40 accepted control inventory differs")
        inventory = a.p40.with_suffix("") / "native-target-inventory"
        a.runner = a.p43.with_suffix("") / "runner-alignment-shift-control" / "ee_game_runner.exe"
        dependencies = lambda: {x.name: sha(x) for x in a.runner.parent.glob("*.dll")}
        verify_runner_identity(sha(a.runner), dependencies(), audit)
        require(inventory_hashes(inventory) == hashes, "retained P40 native inventory differs")
        env = replay_environment(root)
        require(bool(env.get("PS2_MEMCARD")), "set PS2_MEMCARD to the original replay card")
        inputs = dict(elf=a.elf, recording=a.recording, memcard=Path(env["PS2_MEMCARD"]).resolve(),
                      p22_pgo_library=a.ee_library)
        frozen = {k: sha(v) for k, v in inputs.items()}
        require(frozen == audit["inputs"] == p40["inputs"], "replay inputs differ")
        env.update(PS2_VU1_AOT="static", PS2_VU1_REQUIRE_NATIVE="1", PS2_PAD0_SCRIPT=recording_script(a.recording.read_text(encoding="utf-8", errors="replace")),
                   PS2_RTC_FIXED_UTC="1795671645", PS2_VU1_ASYNC="1", PS2_GS_ASYNC="1",
                   PS2_VU1_JOIN_AT_FIELD="1", PS2_VU1_BACKGROUND_POLL_STRIDE="1",
                   PS2_VIF1_BATCH_VU1_LAUNCHES="0", PS2_VIF1_BATCH_VU1_LIMIT="8",
                   PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT="0", PS2_RUNTIME_PROFILE="0",
                   PS2_VU1_WORKER_PROFILE="0", PS2_VU1_NATIVE_OVERLAP_PROFILE="0",
                   PS2_REPORT_CLOCK_STRIDE="256", PS2_SKIP_DISABLED_PROFILE_SCOPES="1",
                   PS2_P5Q_PRESENT_PROGRESS="1", PS2_VU1_MEMO_SHADOW="0",
                   PS2_PROFILE_PCS="0", PS2_PROFILE_HORIZON="0", PS2_REPORT_HOTSPOTS="0",
                   PS2_REPORT_BOUNDARY_TIMING="0", PS2_IOP_REUSE_READY_CACHE="0",
                   PS2_IOP_COALESCE_IDLE_TURNS="0", PS2_IOP_FAST_QUIET_TURNS="0",
                   PS2_SPU2_CLOCK_FAST_PATH="0", PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                   PS2_PROFILE_EE_PHASES="0", PS2_EE_REUSE_EVENT_BUDGET="0",
                   PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0", PS2_HOST_CORE_PLACEMENT="unrestricted")
        env.update(fastmem_environment("baseline"))
        for key in ("LLVM_PROFILE_FILE", "PS2_VU1_WORKER_PROFILE_WINDOW"):
            env.pop(key, None)
        env.update(PS2_VU1_DETERMINISTIC_JOIN="0", PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="1",
                   PS2_VIF1_JOIN_PROFILE="0", PS2_VIF1_DETERMINISTIC_BATCH="1",
                   PS2_VIF1_BATCH_VU1_LAUNCHES="1", PS2_VIF1_BATCH_VU1_PROBE="0",
                   PS2_VIF1_BATCH_VU1_LIMIT="32", PS2_VU1_WORKER_PROFILE="0")
        for key in ("PS2_PROFILE_PCS_FIRST", "PS2_PROFILE_PCS_LAST"):
            env.pop(key, None)
        summary.update(p40_sha256=P40_SHA, p43_sha256=P43_SHA, p43_revalidated_runs=9,
                       inputs=frozen, inventory_sha256=hashes, runner_sha256=sha(a.runner),
                       runner_dependency_sha256=dependencies())
        a.max_dispatches = 40000000
        a.timeout_seconds = 600
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        for name in ("runner-scopes", "late-native-pcs"):
            arm = dict(env, PS2_RUNTIME_PROFILE="1",
                       PS2_PROFILE_PCS="1" if name == "late-native-pcs" else "0")
            if name == "late-native-pcs":
                arm.update(PS2_PROFILE_PCS_FIRST="35000001", PS2_PROFILE_PCS_LAST="39500000")
            folder = a.out / name
            print("P47:", name, flush=True)
            row = run_one(a, a.ee_library, folder, arm)
            archived.extend(path for path in folder.iterdir() if path.is_file())
            summary["runs"].append(row)
            row.update(name=name, runner_sha256=sha(a.runner))
            row.update(validate_gameplay(folder, row, a.max_dispatches, 2250, 2480,
                                        1, 1, 0, 0, False, 1, 0, 32, observation_join=1))
            stdout = (folder / "stdout.log").read_bytes().splitlines()
            require(any(line.startswith(b"GS async: enabled") for line in stdout) and
                    b"VIF1 deterministic batch: 1" in stdout, "P47 runtime policy differs")
            report = json.loads((folder / "report.json").read_bytes())
            profile = extract_profile(report, folder / "stderr.log", True)
            actual = normalize(report)
            if actual["vu1_worker"]["compiled_attempted_pairs"]:
                require(worker_profile_diagnostic(report["vu1_worker"]) ==
                        report["vu1_aot"]["native_pairs"] == report["vu1_worker"]["attempted_pairs"] and
                        expected["vu1_worker"]["compiled_attempted_pairs"] == 0,
                        "profiled worker coverage differs")
                actual["vu1_worker"]["compiled_attempted_pairs"] = 0
            row["batch_transport"] = reconcile_batched_worker(actual, expected, row, 32)
            require(row["batch_transport"] == TRANSPORT and actual == expected and
                    raw_trace(folder / "stdout.log") == trace and sha(folder / "gs-webgpu.ppm") == image,
                    name + ": architectural gate failed")
            row["observed_equivalence"] = True
            row["runner_profile"] = profile["runner_thread"]
            row["scope_ranking"] = rank_scopes(profile["runner_thread"])
            row["interval_count"] = len(profile["intervals"])
            row["complete_late_intervals"] = [
                i for i in profile["intervals"] if i["start_dispatch"] >= 35000000 and
                i["end_dispatch"] > i["start_dispatch"]]
            row["unattributed"] = profile["unattributed"]
            if name == "late-native-pcs":
                require(b"EE PC profile window: first=35000001 last=39500000 (native entry ordinal)" in stdout,
                        "P47 PC window differs")
                pc_file = folder / "report.json.pc-profile.csv"
                row["pc_profile_sha256"] = sha(pc_file)
                row["pc_ranking"] = rank_pc_csv(pc_file.read_bytes())
            else:
                require(not (folder / "report.json.pc-profile.csv").exists(), "PC profiling leaked")
        verify_runner_identity(sha(a.runner), dependencies(), audit)
        require(inventory_hashes(inventory) == hashes and {k: sha(v) for k, v in inputs.items()} == frozen,
                "P47 inputs changed")
        summary["observed_equivalence"] = True
    except Exception as exc:
        summary["error"] = str(exc)
    finally:
        receipt = a.out / "ee-attribution.json"
        receipt.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
        archived.append(receipt)
        with zipfile.ZipFile(archive_path, "x", compression=zipfile.ZIP_DEFLATED) as archive:
            for file in archived:
                if file.is_file():
                    archive.write(file, file.relative_to(a.out).as_posix())
        print("P47 archive:", archive_path)
    if summary["error"] is not None:
        print("P47 refused:", summary["error"])
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
