#!/usr/bin/env python3
"""P44: profile the unchanged native P40 inventory using the saved P43 control.

No builds, retraining or arithmetic changes. Capture actual hot COFF objects,
disassembly and authenticated IR to guide the next focused experiment.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import zipfile

from replay_vif1_join_attribution import (
    P40_SHA, require, raw_trace, inventory_hashes, repeat_pgo_batch_order,
    summarize_repeat_pgo_batch, reconcile_batched_worker, rank_hot_programs,
    capture_ranked_ir,
)
from replay_ee_dedup_experiment import replay_environment, run_one, sha
from replay_ee_graphics_profile import normalize
from run_gameplay_throughput import recording_script, validate_gameplay
from ee_fastmem_evidence import fastmem_environment
from vu1_clz_experiment import zen2_target_evidence, logged

P43_SHA = "2ea45edc932f42275e8550e4598df925a4a912b881f5b17a1804a0e3bde240dd"
TRANSPORT = dict(worker_jobs=55730, extra_launches=326907, batched_jobs=43843,
                 saved_handoffs=326907, guest_launches=382637)


def verify_inventory_receipts(control, candidate):
    require(len(control) == len(candidate) == 114 and control.keys() == candidate.keys(),
            "P43 inventory file set differs")
    require({k for k in control if control[k] != candidate[k]} ==
            {"ir/program_52.ll", "program_52.obj"}, "P43 isolated changes differ")


def verify_runner_identity(runner, dependencies, receipt):
    require(runner == receipt["alignment_build"]["control_sha256"] and
            dependencies == receipt["runner_dependency_sha256"],
            "saved P43 control runner or dependencies differ")


def authenticate_p43(path, reference):
    require(sha(path) == P43_SHA, "P43 archive SHA differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P43 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vu1-alignment-shift-v1" and audit["error"] is None and
                audit["observed_equivalence"] is True and audit["host_pgo_used"] and
                not audit["host_pgo_retrained"] and audit["host_ipo"], "P43 receipt differs")
        build = audit["alignment_build"]
        control = audit["alignment_inventory"]["control_inventory_sha256"]
        candidate = build["candidate_inventory_sha256"]
        verify_inventory_receipts(control, candidate)
        require(audit["alignment_inventory"]["unchanged_files"] == 112 and
                build["host_objects_unchanged"] == 92 and
                hashlib.sha256(archive.read("alignment-shift-inventory/ir/program_52.ll")).hexdigest() ==
                candidate["ir/program_52.ll"] and
                hashlib.sha256(archive.read("p36-training.profdata")).hexdigest() == build["profile_sha256"],
                "P43 archived IR/profile evidence differs")
        for opt in (0, 3):
            require(archive.read(f"alignment-probe/run-O{opt}.log").strip() ==
                    b"12582912 exact add/sub lanes", "P43 probe log differs")
        reference.mkdir()
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            (reference / name).write_bytes(archive.read("p22-reference/" + name))
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        require(len(trace) == 169591, "P43 reference trace count differs")
        order = repeat_pgo_batch_order()
        require(len(audit["runs"]) == len(order), "P43 run count differs")
        for row, (group, arm, _) in zip(audit["runs"], order):
            name = f"g{group}-{arm}"
            require(row["name"] == name and row["comparison_group"] == group and
                    row["comparison_arm"] == arm and not row["profile_enabled"] and
                    row["returncode"] == 4 and row["observed_equivalence"] and
                    row["runner_sha256"] == build["candidate_sha256" if arm == "b" else "control_sha256"],
                    "P43 run receipt differs")
            raw = archive.read(name + "/report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(name + "/gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image and report["vu1_worker"] == row["worker"],
                    "P43 report/image/worker receipt differs")
            require([line for line in archive.read(name + "/stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P43 raw trace differs")
            actual = normalize(report)
            require(reconcile_batched_worker(actual, expected, row, 32) ==
                    row["batch_transport"] == TRANSPORT and actual == expected,
                    "P43 architectural gate failed")
        comparison = summarize_repeat_pgo_batch(audit["runs"])
        require(comparison == audit["comparison"] and not comparison["all_groups_above_noise"],
                "P43 performance receipt differs")
    return audit


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p40", "p43", "elf", "disc", "recording", "ee-library", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    a = parser.parse_args()
    for key, value in vars(a).items():
        setattr(a, key, value.resolve())
    root = Path(__file__).resolve().parents[1]
    archive_path = a.out.with_suffix(".zip")
    require(not a.out.exists() and not archive_path.exists(), "choose a fresh output directory")
    a.out.mkdir(parents=True)
    summary = dict(schema="ps2-vu1-native-hot-capture-v1", diagnostic_only=True,
                   saved_runner_only=True, host_pgo_retrained=False, error=None,
                   observed_equivalence=False, runs=[])
    archived = []
    try:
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
                   PS2_VIF1_BATCH_VU1_LIMIT="32", PS2_VU1_WORKER_PROFILE="1",
                   PS2_VU1_WORKER_PROFILE_WINDOW="35000000,39500000")
        clang = shutil.which("clang", path=env.get("PATH"))
        objdump = shutil.which("llvm-objdump", path=env.get("PATH"))
        require(clang and objdump, "LLVM clang and llvm-objdump must be on PATH")
        flags = p40["native_target_inventory"]["native_flags"]
        target_log = a.out / "native-target.log"
        logged([clang, *flags, "-###", "-c", inventory / "ir/program_52.ll"],
               target_log, env, archived)
        target = zen2_target_evidence(target_log.read_text(encoding="utf-8"))
        require(target == p40["native_target_inventory"]["target_evidence"], "P44 native target differs")
        summary.update(p40_sha256=P40_SHA, p43_sha256=P43_SHA, p43_revalidated_runs=9,
                       inputs=frozen, inventory_sha256=hashes, runner_sha256=sha(a.runner),
                       runner_dependency_sha256=dependencies(), target_evidence=target)
        a.max_dispatches = 40000000
        a.timeout_seconds = 600
        folder = a.out / "native-hot-vu1"
        row = run_one(a, a.ee_library, folder, env)
        archived.extend(path for path in folder.iterdir() if path.is_file())
        summary["runs"].append(row)
        row.update(name="native-hot-vu1", runner_sha256=sha(a.runner))
        row.update(validate_gameplay(folder, row, a.max_dispatches, 2250, 2480,
                                    1, 1, 0, 0, False, 1, 0, 32, observation_join=1))
        stdout = (folder / "stdout.log").read_bytes().splitlines()
        require(any(line.startswith(b"GS async: enabled") for line in stdout) and
                b"VIF1 deterministic batch: 1" in stdout, "P44 runtime policy differs")
        report = json.loads((folder / "report.json").read_bytes())
        ranking = rank_hot_programs(report, (folder / "stderr.log").read_bytes(), a.max_dispatches)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        actual = normalize(report)
        require(expected["vu1_worker"]["compiled_attempted_pairs"] == 0, "unexpected reference profile")
        actual["vu1_worker"]["compiled_attempted_pairs"] = 0
        row["batch_transport"] = reconcile_batched_worker(actual, expected, row, 32)
        require(row["batch_transport"] == TRANSPORT and actual == expected and
                raw_trace(folder / "stdout.log") == raw_trace(reference / "stdout.log") and
                sha(folder / "gs-webgpu.ppm") == sha(reference / "gs-webgpu.ppm"),
                "P44 architectural gate failed")
        row["observed_equivalence"] = True
        summary["ranking"] = ranking
        capture = a.out / "hot-vu1-ir.zip"
        selection = capture_ranked_ir(inventory, hashes, ranking, capture)
        archived.append(capture)
        summary["hot_ir_sha256"] = sha(capture)
        summary["hot_ir"] = selection
        binary_dir = a.out / "hot-native"
        binary_dir.mkdir()
        summary["hot_native"] = []
        for selected in selection["selected"]:
            i = selected["library_index"]
            original = inventory / f"program_{i}.obj"
            obj = binary_dir / original.name
            shutil.copyfile(original, obj)
            require(sha(obj) == hashes[original.name], "captured native object differs")
            archived.append(obj)
            assembly = binary_dir / f"program_{i}.disasm.txt"
            logged([objdump, "-d", obj], assembly, env, archived)
            require(f"ee_vu1_program_{i}" in assembly.read_text(encoding="utf-8", errors="replace"),
                    "native disassembly missing guest entry")
            summary["hot_native"].append(dict(library_index=i, object_sha256=sha(obj),
                                              object_bytes=obj.stat().st_size,
                                              disassembly_sha256=sha(assembly)))
        verify_runner_identity(sha(a.runner), dependencies(), audit)
        require(inventory_hashes(inventory) == hashes and {k: sha(v) for k, v in inputs.items()} == frozen,
                "P44 input changed during execution")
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
        print("P44 archive:", archive_path)
    if summary["error"] is not None:
        print("P44 refused:", summary["error"])
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
