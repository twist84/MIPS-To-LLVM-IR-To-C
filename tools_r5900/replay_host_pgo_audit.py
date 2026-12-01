#!/usr/bin/env python3
"""P20: replay exact saved P19 runners with deterministic VU1 publication.

This is a diagnostic A/A/B comparison, not a throughput benchmark.
No rebuilding, retraining, guest IR modification or relaxed async gate.
"""
import argparse
import json
import os
from pathlib import Path
import zipfile

from replay_ee_dedup_experiment import (
    read_json, replay_environment, run_one, sha, terminal_budget,
    trace_comparison, validate_raster_library,
)
from replay_ee_graphics_profile import normalize
from run_gameplay_throughput import (
    recording_script, scripted_polls, iop_service_evidence,
)
from ee_fastmem_evidence import fastmem_environment, fastmem_evidence
from ee_host_core_evidence import host_core_evidence


def compare(left, right):
    a = normalize(read_json(left / "report.json"))
    b = normalize(read_json(right / "report.json"))
    differences = sorted(key for key in a.keys() | b.keys()
                         if key not in a or key not in b or a[key] != b[key])
    trace = trace_comparison(left / "stdout.log", right / "stdout.log")
    images = sha(left / "gs-webgpu.ppm") == sha(right / "gs-webgpu.ppm")
    exact_trace = (trace["common_samples"] > 0 and
                   trace["different_common_samples"] == 0 and trace["unpaired_samples"] == 0)
    return {"normalized_report_different_keys": differences,
            "normalized_report_match": not differences,
            "image_match": images, "sampled_trace": trace,
            "sampled_trace_match": exact_trace,
            "observed_equivalence": not differences and images and exact_trace}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("prior", "profile", "elf", "disc", "recording", "out"):
        parser.add_argument("--" + key, type=Path, required=True)
    a = parser.parse_args()
    for key, value in vars(a).items():
        setattr(a, key, value.resolve())
    saved = a.prior.with_suffix("")
    if a.out.exists() or a.out.with_suffix(".zip").exists():
        parser.error("use a fresh output directory")
    if any(a.out.is_relative_to(path) or path.is_relative_to(a.out)
           for path in (saved, a.profile, a.disc, a.elf, a.recording, a.prior)):
        parser.error("output overlaps input")
    a.out.mkdir(parents=True)
    summary = {"schema": "ps2-host-pgo-deterministic-audit-v1", "error": None,
               "attribution_only": True, "runs": []}
    try:
        with zipfile.ZipFile(a.prior) as archive:
            prior = json.loads(archive.read("gameplay-throughput.json"))
        build = prior["host_pgo_build"]
        if (prior["error"] is not None or len(prior["runs"]) != 9 or
                not build["training_excluded_from_comparisons"]):
            raise ValueError("complete P19 archive required")
        a.max_dispatches = 40000000
        a.timeout_seconds = 600
        for row in prior["runs"]:
            if row["returncode"] != 4 or row.get("error"):
                raise ValueError("P19 execution not complete")
        library, _, _ = validate_raster_library(a.profile, a.elf)
        env = replay_environment(Path(__file__).resolve().parents[1])
        if not env.get("PS2_MEMCARD"):
            raise ValueError("set PS2_MEMCARD to the original gameplay memory card")
        card = Path(env["PS2_MEMCARD"]).resolve()
        inputs = {"elf": a.elf, "ee_library": library, "recording": a.recording,
                  "memcard": card, "translation_cache": a.profile / "translation-cache.json",
                  "ee_metadata": a.profile / "ir" / "ee_functions.json"}
        if any(sha(path) != prior["inputs"][key] for key, path in inputs.items()):
            raise ValueError("P19 input identity mismatch")
        control = saved / "runner-ipo" / "ee_game_runner.exe"
        candidate = saved / "runner-pgo-use" / "ee_game_runner.exe"
        for runner, key in ((control, "control_runner_sha256"),
                            (candidate, "candidate_runner_sha256")):
            if sha(runner) != build[key]:
                raise ValueError("saved runner differs from P19 receipt")
            dependencies = {path.name: sha(path) for path in runner.parent.glob("*.dll")}
            if dependencies != build["shared_dependency_sha256"]:
                raise ValueError("saved runner dependencies differ from P19 receipt")
            inputs[key] = runner
            for name in dependencies:
                inputs[key + "/" + name] = runner.parent / name
        # Freeze all selected guest input and binary identities across this audit.
        hashes = {key: sha(path) for key, path in inputs.items()}
        summary["input_sha256"] = hashes
        summary["prior_archive_sha256"] = sha(a.prior)
        summary["prior_reference_image_sha256"] = prior["p10_reference_image_sha256"]
        script = recording_script(a.recording.read_text(encoding="utf-8", errors="replace"))
        if script != prior["pad_script"]:
            raise ValueError("P19 controller script differs")
        env.update(PS2_VU1_AOT="static", PS2_VU1_REQUIRE_NATIVE="1", PS2_PAD0_SCRIPT=script,
                   PS2_RTC_FIXED_UTC=str(prior["reference_rtc"]),
                   PS2_VU1_ASYNC="1", PS2_GS_ASYNC="0",
                   PS2_VU1_DETERMINISTIC_JOIN="1", PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="0",
                   PS2_VU1_JOIN_AT_FIELD="1", PS2_VU1_BACKGROUND_POLL_STRIDE="1",
                   PS2_VIF1_BATCH_VU1_LAUNCHES="0", PS2_VIF1_BATCH_VU1_LIMIT="8",
                   PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT="0",
                   PS2_RUNTIME_PROFILE="0", PS2_VU1_WORKER_PROFILE="0",
                   PS2_VU1_NATIVE_OVERLAP_PROFILE="0", PS2_REPORT_CLOCK_STRIDE="256",
                   PS2_SKIP_DISABLED_PROFILE_SCOPES="1", PS2_P5Q_PRESENT_PROGRESS="1",
                   PS2_VU1_MEMO_SHADOW="0", PS2_PROFILE_PCS="0", PS2_PROFILE_HORIZON="0",
                   PS2_REPORT_HOTSPOTS="0", PS2_REPORT_BOUNDARY_TIMING="0",
                   PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                   PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                   PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                   PS2_PROFILE_EE_PHASES="0", PS2_EE_REUSE_EVENT_BUDGET="0",
                   PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0",
                   PS2_HOST_CORE_PLACEMENT="unrestricted")
        env.update(fastmem_environment("baseline"))
        for key in ("LLVM_PROFILE_FILE", "PS2_VU1_WORKER_PROFILE_WINDOW"):
            env.pop(key, None)
        for name, runner in (("baseline", control), ("control", control), ("candidate", candidate)):
            a.runner = runner
            folder = a.out / name
            print("P20 deterministic audit:", name, flush=True)
            row = run_one(a, library, folder, env)
            row.update(arm=name, folder=name, runner_sha256=sha(runner))
            summary["runs"].append(row)
            if row["returncode"] != 4 or not terminal_budget(folder, a.max_dispatches):
                raise ValueError(name + ": incomplete replay")
            report = read_json(folder / "report.json")
            worker, aot, vif = report["vu1_worker"], report["vu1_aot"], report["m2_vif1_producer"]
            if (not worker["enabled"] or not worker["collected_jobs"] or
                    not worker["controller_wait_calls"] or worker["rejected_jobs"] or
                    worker["host_failures"] or not aot["native_pairs"] or
                    aot["interpreter_fallbacks"] or vif["vu_start_rejections"] or
                    report["timing_observer_failed"] or report["m2_iop_guest_fault"] or
                    not report["m2_gs_presentation"]["window_present_succeeded"]):
                raise ValueError(name + ": native/worker/device safety or join exercise failed")
            stdout = (folder / "stdout.log").read_bytes()
            lines = stdout.splitlines()
            for marker in (b"VU1 deterministic first-service join: 1",
                           b"VU1 deterministic observation join: 0",
                           b"VU1 join at field: 1",
                           b"VU1 background poll stride: 1",
                           b"VIF1 batch VU1 launches: 0"):
                if lines.count(marker) != 1:
                    raise ValueError(name + ": missing deterministic policy: " + str(marker))
            if any(line.startswith(b"GS async: enabled") for line in lines):
                raise ValueError(name + ": unexpected GS worker")
            stderr = (folder / "stderr.log").read_bytes()
            row["iop_service"] = iop_service_evidence(stdout, a.max_dispatches, False, False)
            if row["iop_service"]["debt"]:
                raise ValueError(name + ": outstanding IOP debt")
            row.update(scripted_polls(stderr, report["m2_iop_sio2"]["pad0_polls"]))
            if row["script_steps"] != prior["host_pgo_training"]["script_steps"]:
                raise ValueError(name + ": controller script incomplete")
            row.update(final_fields=report["gs_fields_started"],
                       final_pc=report["final_pc"], ee_cycles=report["ee_cycles"],
                       guest_instruction_attempts=report["guest_instruction_attempts"],
                       vif1_starts=vif["vu_program_starts"], native_pairs=aot["native_pairs"],
                       image_sha256=sha(folder / "gs-webgpu.ppm"),
                       worker=worker, fastmem=fastmem_evidence(stdout, "baseline"),
                       host_core=host_core_evidence(stdout, "unrestricted"))
        summary["aa"] = compare(a.out / "baseline", a.out / "control")
        summary["ab"] = compare(a.out / "baseline", a.out / "candidate")
        summary["control_candidate"] = compare(a.out / "control", a.out / "candidate")
        summary["observed_equivalence"] = all(summary[key]["observed_equivalence"]
                                               for key in ("aa", "ab", "control_candidate"))
        if hashes != {key: sha(path) for key, path in inputs.items()}:
            raise ValueError("audit inputs changed")
    except (OSError, KeyError, ValueError, zipfile.BadZipFile) as error:
        summary["error"] = str(error)
    result = a.out / "host-pgo-audit.json"
    result.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    with zipfile.ZipFile(a.out.with_suffix(".zip"), "x", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(a.out.rglob("*")):
            if path.is_file():
                archive.write(path, path.relative_to(a.out).as_posix())
    print("P20 archive:", a.out.with_suffix(".zip"), flush=True)
    return int(summary["error"] is not None)


if __name__ == "__main__":
    raise SystemExit(main())
