#!/usr/bin/env python3
"""P45: matched isolated Booth signed-digit lowering on program 52."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import zipfile

from replay_vif1_join_attribution import (
    P36_SHA, P40_SHA, require, raw_trace, inventory_hashes, repeat_pgo_batch_order,
    summarize_repeat_pgo_batch, reconcile_batched_worker, rank_hot_programs,
)
from replay_vu1_native_hot_capture import P43_SHA, TRANSPORT, authenticate_p43, verify_inventory_receipts
from replay_ee_dedup_experiment import replay_environment, run_one, sha
from replay_ee_graphics_profile import normalize
from run_gameplay_throughput import recording_script, validate_gameplay
from ee_fastmem_evidence import fastmem_environment
from vu1_clz_experiment import prepare

P44_SHA = "e1fb27985c851bf19b05021235ef17be0ab0a58f58fe113d0ad7c37a36dd5d46"


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def authenticate_p44(path, reference, p40, p43):
    require(sha(path) == P44_SHA, "P44 archive SHA differs")
    hashes = p40["native_target_build"]["candidate_inventory_sha256"]
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P44 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vu1-native-hot-capture-v1" and audit["error"] is None and
                audit["observed_equivalence"] is True and audit["diagnostic_only"] and
                audit["saved_runner_only"] and not audit["host_pgo_retrained"] and
                audit["p40_sha256"] == P40_SHA and audit["p43_sha256"] == P43_SHA and
                audit["inputs"] == p40["inputs"] == p43["inputs"] and
                audit["inventory_sha256"] == hashes == p43["alignment_inventory"]["control_inventory_sha256"] and
                audit["runner_sha256"] == p43["alignment_build"]["control_sha256"] and
                audit["runner_dependency_sha256"] == p43["runner_dependency_sha256"] and
                audit["target_evidence"] == p40["native_target_inventory"]["target_evidence"],
                "P44 provenance differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P44 reference differs")
        require(len(audit["runs"]) == 1, "P44 run inventory differs")
        row = audit["runs"][0]
        prefix = "native-hot-vu1/"
        raw = archive.read(prefix + "report.json")
        report = json.loads(raw)
        require(row["observed_equivalence"] is True and row["returncode"] == 4 and
                row["runner_sha256"] == audit["runner_sha256"] and
                digest(raw) == row["report_sha256"] and report["vu1_worker"] == row["worker"] and
                digest(archive.read(prefix + "gs-webgpu.ppm")) == row["image_sha256"] ==
                sha(reference / "gs-webgpu.ppm"), "P44 report/image/worker differs")
        require([line for line in archive.read(prefix + "stdout.log").splitlines()
                 if line.startswith(b"dispatch=")] == raw_trace(reference / "stdout.log"), "P44 trace differs")
        ranking = rank_hot_programs(report, archive.read(prefix + "stderr.log"), 40000000)
        require(ranking == audit["ranking"] and ranking["full"][0]["library_index"] == 52,
                "P44 native ranking differs")
        actual = normalize(report)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        require(expected["vu1_worker"]["compiled_attempted_pairs"] == 0, "unexpected reference profile")
        actual["vu1_worker"]["compiled_attempted_pairs"] = 0
        require(reconcile_batched_worker(actual, expected, row, 32) ==
                row["batch_transport"] == TRANSPORT and actual == expected, "P44 architectural gate failed")
        nested = archive.read("hot-vu1-ir.zip")
        require(digest(nested) == audit["hot_ir_sha256"], "P44 nested archive differs")
        with zipfile.ZipFile(io.BytesIO(nested)) as hot:
            selection = json.loads(hot.read("selection.json"))
            require(hot.testzip() is None and selection == audit["hot_ir"] and selection["ranking"] == ranking and
                    set(hot.namelist()) == set(selection["source_sha256"]) | {"selection.json"},
                    "P44 captured IR inventory differs")
            for name, value in selection["source_sha256"].items():
                require(digest(hot.read(name)) == value == hashes[name], "P44 captured source differs")
        native = audit["hot_native"]
        require(len(native) == 5 and {row["library_index"] for row in native} ==
                {row["library_index"] for row in selection["selected"]}, "P44 native capture set differs")
        for row in native:
            name = f"program_{row['library_index']}"
            obj = archive.read("hot-native/" + name + ".obj")
            asm = archive.read("hot-native/" + name + ".disasm.txt")
            require(obj[:2] == b"\x64\x86" and len(obj) == row["object_bytes"] and
                    digest(obj) == row["object_sha256"] == hashes[name + ".obj"] and
                    digest(asm) == row["disassembly_sha256"], "P44 actual native object/disassembly differs")
    return {"archive_sha256": P44_SHA, "revalidated_runs": 1, "verified_native_objects": 5}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p36", "p40", "p43", "p44", "elf", "disc", "recording", "ee-library", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--jobs", type=int, default=8)
    a = parser.parse_args()
    for key, value in vars(a).items():
        if isinstance(value, Path):
            setattr(a, key, value.resolve())
    root = Path(__file__).resolve().parents[1]
    archive_path = a.out.with_suffix(".zip")
    require(a.jobs > 0 and not a.out.exists() and not archive_path.exists(), "choose a fresh output directory")
    a.out.mkdir(parents=True)
    summary = dict(schema="ps2-vu1-booth-signed-digit-v1", diagnostic_only=False,
                   host_pgo_retrained=False, host_pgo_used=True, error=None,
                   observed_equivalence=False, runs=[])
    archived = []
    try:
        reference = a.out / "p22-reference"
        audit = authenticate_p43(a.p43, reference)
        archived.extend(reference.iterdir())
        require(sha(a.p40) == P40_SHA and sha(a.p36) == P36_SHA, "P40/P36 archive SHA differs")
        with zipfile.ZipFile(a.p40) as prior:
            require(prior.testzip() is None, "P40 CRC failure")
            p40 = json.loads(prior.read("join-attribution.json"))
        with zipfile.ZipFile(a.p36) as prior:
            require(prior.testzip() is None, "P36 CRC failure")
            p36 = json.loads(prior.read("join-attribution.json"))
            require(digest(prior.read("host-pgo-profile/training.profdata")) ==
                    p36["matched_host_pgo"]["profile_sha256"]["merged"] ==
                    p40["native_target_build"]["profile_sha256"] ==
                    audit["alignment_build"]["profile_sha256"], "P36 profile identity differs")
        hashes = p40["native_target_build"]["candidate_inventory_sha256"]
        require(p40["comparison"]["all_groups_above_noise"] and
                hashes == audit["alignment_inventory"]["control_inventory_sha256"] and
                p36["runner_dependency_sha256"] == audit["runner_dependency_sha256"],
                "accepted native inventory or dependencies differ")
        summary["p44_revalidation"] = authenticate_p44(a.p44, reference, p40, audit)
        inventory = a.p40.with_suffix("") / "native-target-inventory"
        require(inventory_hashes(inventory) == hashes, "retained P40 inventory differs")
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
        a.repeat_combined_pgo_prior = a.p36
        dependencies = audit["runner_dependency_sha256"]
        summary.update(inputs=frozen, inventory_sha256=hashes, p36_sha256=P36_SHA,
                       p40_sha256=P40_SHA, p43_sha256=P43_SHA, runner_dependency_sha256=dependencies)
        control, candidate, candidate_dir, profile = prepare(
            a, root, env, inventory, hashes, p36, dependencies, archived, summary,
            shift_target=p40["native_target_inventory"], booth_signed_digit=True)
        build = summary["booth_build"]
        verify_inventory_receipts(hashes, build["candidate_inventory_sha256"])
        a.max_dispatches = 40000000
        a.timeout_seconds = 600
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        for group, arm, _ in repeat_pgo_batch_order():
            name = f"g{group}-{arm}"
            a.runner = candidate if arm == "b" else control
            folder = a.out / name
            print("P45:", name, flush=True)
            row = run_one(a, a.ee_library, folder, env)
            archived.extend(path for path in folder.iterdir() if path.is_file())
            summary["runs"].append(row)
            row.update(name=name, comparison_group=group, comparison_arm=arm,
                       profile_enabled=False, runner_sha256=sha(a.runner))
            row.update(validate_gameplay(folder, row, a.max_dispatches, 2250, 2480,
                                        1, 1, 0, 0, False, 1, 0, 32, observation_join=1))
            stdout = (folder / "stdout.log").read_bytes().splitlines()
            require(any(line.startswith(b"GS async: enabled") for line in stdout) and
                    b"VIF1 deterministic batch: 1" in stdout, "P45 runtime policy differs")
            report = json.loads((folder / "report.json").read_bytes())
            require(not report["runtime_profile"]["enabled"] and
                    report["vu1_worker"]["compiled_attempted_pairs"] == 0 and
                    "vif1_join_profile" not in report and "vif1_dependency_profile" not in report,
                    "profiling leaked into performance run")
            actual = normalize(report)
            row["batch_transport"] = reconcile_batched_worker(actual, expected, row, 32)
            require(row["batch_transport"] == TRANSPORT and actual == expected and
                    raw_trace(folder / "stdout.log") == trace and sha(folder / "gs-webgpu.ppm") == image,
                    name + ": architectural gate failed")
            row["observed_equivalence"] = True
        require(sha(control) == build["control_sha256"] and sha(candidate) == build["candidate_sha256"] and
                sha(profile) == build["profile_sha256"] and inventory_hashes(inventory) == hashes and
                inventory_hashes(candidate_dir) == build["candidate_inventory_sha256"] and
                {k: sha(v) for k, v in inputs.items()} == frozen, "P45 input changed during execution")
        for runner in (control, candidate):
            require({x.name: sha(x) for x in runner.parent.glob("*.dll")} == dependencies,
                    "P45 dependency changed")
        summary["comparison"] = summarize_repeat_pgo_batch(summary["runs"])
        summary["observed_equivalence"] = True
    except Exception as exc:
        summary["error"] = str(exc)
    finally:
        receipt = a.out / "join-attribution.json"
        receipt.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
        archived.append(receipt)
        with zipfile.ZipFile(archive_path, "x", compression=zipfile.ZIP_DEFLATED) as archive:
            for path in archived:
                if path.is_file():
                    archive.write(path, path.relative_to(a.out).as_posix())
        print("P45 archive:", archive_path)
    if summary["error"] is not None:
        print("P45 refused:", summary["error"])
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
