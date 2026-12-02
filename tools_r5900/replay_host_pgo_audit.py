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
import subprocess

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


def compare(left, right, *, overlap_diagnostic=False, worker_diagnostic=False):
    a = normalize(read_json(left / "report.json"))
    b = normalize(read_json(right / "report.json"))
    if overlap_diagnostic:
        # These are exclusively read-only native-overlap diagnostic counters.
        # Keep all other report fields, sampled transitions and images exact.
        from ee_host_guest_pgo import native_overlap_diagnostic
        measured = native_overlap_diagnostic(read_json(right / "report.json")["vu1_worker"])
        if a["vu1_worker"]["native_overlap_profile"] is not False or any(
                a["vu1_worker"][key] for key in measured if key != "ee_native_overlap_wall_ns"):
            raise ValueError("reference unexpectedly contains overlap diagnostics")
        for key in ("native_overlap_profile", *measured):
            a["vu1_worker"].pop(key, None)
            b["vu1_worker"].pop(key, None)
    if worker_diagnostic:
        from ee_host_guest_pgo import worker_profile_diagnostic
        worker_profile_diagnostic(read_json(right / "report.json")["vu1_worker"])
        if a["vu1_worker"]["compiled_attempted_pairs"] != 0:
            raise ValueError("reference unexpectedly contains worker diagnostics")
        a["vu1_worker"].pop("compiled_attempted_pairs")
        b["vu1_worker"].pop("compiled_attempted_pairs")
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
    parser.add_argument("--guest-pgo-capture", type=Path, help="P10 capture; isolate EE IR PGO on 29 hot modules")
    parser.add_argument("--guest-pgo-all", action="store_true",
                        help="instrument the complete EE inventory and optimize exercised modules")
    parser.add_argument("--guest-thinlto-prior", type=Path,
                        help="successful P22 archive and saved directory; compare full guest ThinLTO without PGO")
    parser.add_argument("--guest-combined-prior", type=Path,
                        help="successful P23 archive and saved directory; add P22 PGO to ThinLTO")
    parser.add_argument("--vu1-pgo-build", type=Path,
                        help="active Ninja Release build; profile P19's authenticated P6 guest VU1 inventory")
    parser.add_argument("--vu1-thinlto-prior", type=Path,
                        help="P25 archive; compare VU1 ThinLTO and combined profile-use bitcode")
    parser.add_argument("--host-ee-pgo-prior", type=Path,
                        help="P22 archive and saved DLLs; repeated combined host/EE PGO diagnostic")
    parser.add_argument("--host-ee-pgo-async-prior", type=Path,
                        help="successful P27 archive; replay combined matrix asynchronously")
    parser.add_argument("--async-reference", type=Path,
                        help="original P10 capture archive for asynchronous image/work admission")
    parser.add_argument("--scheduling-prior", type=Path,
                        help="completed rejected P28 archive; isolate publication and batching policies")
    parser.add_argument("--observation-prior", type=Path,
                        help="successful P29 repair archive; confirm observation joins and attribute waits")
    parser.add_argument("--worker-attribution-prior", type=Path,
                        help="completed P30 archive; revalidate offline and profile native worker execution")
    parser.add_argument("--jobs", type=int, default=8)
    a = parser.parse_args()
    if a.guest_pgo_all and not a.guest_pgo_capture:
        parser.error("--guest-pgo-all requires --guest-pgo-capture")
    if a.guest_thinlto_prior and not a.guest_pgo_all:
        parser.error("--guest-thinlto-prior requires --guest-pgo-all")
    if a.guest_combined_prior and not a.guest_thinlto_prior:
        parser.error("--guest-combined-prior requires --guest-thinlto-prior")
    if a.vu1_pgo_build and a.guest_pgo_capture:
        parser.error("VU1 PGO and EE guest PGO must be isolated")
    if a.vu1_thinlto_prior and not a.vu1_pgo_build:
        parser.error("--vu1-thinlto-prior requires --vu1-pgo-build")
    if a.host_ee_pgo_prior and (a.vu1_pgo_build or a.guest_pgo_capture):
        parser.error("combined saved-binary audit must be isolated")
    if bool(a.host_ee_pgo_async_prior) != bool(a.async_reference):
        parser.error("asynchronous P27 and P10 reference archives must be supplied together")
    if a.host_ee_pgo_async_prior and not a.host_ee_pgo_prior:
        parser.error("asynchronous combined audit requires --host-ee-pgo-prior")
    if a.scheduling_prior and not a.host_ee_pgo_async_prior:
        parser.error("scheduling isolation requires P27 and P10 inputs")
    if a.observation_prior and not a.scheduling_prior:
        parser.error("observation confirmation requires P28 scheduling prior")
    if a.worker_attribution_prior and not a.observation_prior:
        parser.error("worker attribution requires P29 repair and P30 archives")
    if not 1 <= a.jobs <= 16:
        parser.error("invalid job count")
    for key, value in vars(a).items():
        if isinstance(value, Path):
            setattr(a, key, value.resolve())
    saved = a.prior.with_suffix("")
    if a.out.exists() or a.out.with_suffix(".zip").exists():
        parser.error("use a fresh output directory")
    input_paths = [saved, a.profile, a.disc, a.elf, a.recording, a.prior]
    if a.guest_pgo_capture:
        input_paths.append(a.guest_pgo_capture)
    if a.guest_thinlto_prior:
        input_paths.extend((a.guest_thinlto_prior, a.guest_thinlto_prior.with_suffix("")))
    if a.guest_combined_prior:
        input_paths.extend((a.guest_combined_prior, a.guest_combined_prior.with_suffix("")))
    if a.vu1_pgo_build:
        input_paths.append(a.vu1_pgo_build)
    if a.vu1_thinlto_prior:
        input_paths.append(a.vu1_thinlto_prior)
    if a.host_ee_pgo_prior:
        input_paths.extend((a.host_ee_pgo_prior, a.host_ee_pgo_prior.with_suffix("")))
    if a.host_ee_pgo_async_prior:
        input_paths.extend((a.host_ee_pgo_async_prior, a.async_reference))
    if a.scheduling_prior:
        input_paths.append(a.scheduling_prior)
    if a.observation_prior:
        input_paths.append(a.observation_prior)
    if a.worker_attribution_prior:
        input_paths.append(a.worker_attribution_prior)
    if any(a.out.is_relative_to(path) or path.is_relative_to(a.out)
           for path in input_paths):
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
        guest = None
        vu1 = None
        if a.host_ee_pgo_prior:
            from ee_host_guest_pgo import adopt_ee_pgo, combined_order
            summary["schema"] = "ps2-host-ee-pgo-combined-audit-v1"
            ee_control, ee_pgo, reference, evidence = adopt_ee_pgo(
                a.host_ee_pgo_prior, a.profile, library, hashes,
                summary["prior_archive_sha256"], a.out)
            inputs.update(p22_archive=a.host_ee_pgo_prior, p22_control_library=ee_control,
                          p22_pgo_library=ee_pgo, ee_object_manifest=a.profile / "objects" / "objects.json")
            hashes.update({key: sha(inputs[key]) for key in (
                "p22_archive", "p22_control_library", "p22_pgo_library", "ee_object_manifest")})
            variants = {"baseline": (control, ee_control), "control": (control, ee_control),
                        "host_pgo": (candidate, ee_control), "ee_pgo": (control, ee_pgo),
                        "candidate": (candidate, ee_pgo)}
            order = combined_order()
            combined_labels = {folder: (group, variant) for group, variant, folder in order}
            combined_labels["original"] = (0, "original")
            arms = [("original", control, library)] + [
                (folder, *variants[variant]) for group, variant, folder in order]
            summary["combined_pgo"] = evidence
            summary["combined_order"] = [{"group": group, "variant": variant, "folder": folder}
                                         for group, variant, folder in order]
            summary["reference_comparisons"] = {}
            if a.host_ee_pgo_async_prior:
                from ee_host_guest_pgo import authenticate_p27, authenticate_async_reference
                p27_hash = authenticate_p27(a.host_ee_pgo_async_prior, hashes,
                                            summary["prior_archive_sha256"], evidence)
                with zipfile.ZipFile(a.host_ee_pgo_prior) as archive:
                    p22 = json.loads(archive.read("host-pgo-audit.json"))
                async_reference = authenticate_async_reference(
                    a.async_reference, prior, p22["input_sha256"]["p10_capture"])
                inputs.update(p27_archive=a.host_ee_pgo_async_prior, p10_reference=a.async_reference)
                hashes.update(p27_archive=p27_hash, p10_reference=sha(a.async_reference))
                summary.update(schema="ps2-host-ee-pgo-async-v1", attribution_only=False,
                               asynchronous_reference=async_reference,
                               requested_fields=prior["requested_fields"],
                               visual_review_required=True, cycle_equivalence_required=False)
                env.update(PS2_GS_ASYNC="1", PS2_VU1_DETERMINISTIC_JOIN="0",
                           PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="0", PS2_VU1_JOIN_AT_FIELD="0",
                           PS2_VIF1_BATCH_VU1_LAUNCHES="1", PS2_VIF1_BATCH_VU1_LIMIT="8",
                           PS2_VIF1_BATCH_VU1_PROBE="0", PS2_VIF1_LAUNCH_SUFFIX_PROFILE="0",
                           PS2_VIF1_PREPARE_NARROW_UNPACK="0", PS2_VIF1_REUSE_STAGED_CODE="0")
                if a.scheduling_prior:
                    from ee_host_guest_pgo import authenticate_p28, scheduling_policies, scheduling_order
                    p28_hash = authenticate_p28(a.scheduling_prior, hashes,
                                                summary["prior_archive_sha256"], evidence, async_reference)
                    inputs["p28_archive"] = a.scheduling_prior
                    hashes["p28_archive"] = p28_hash
                    policies = scheduling_policies()
                    policy_order = scheduling_order()
                    policy_labels = {folder: (policy, variant) for policy, variant, folder in policy_order}
                    arms = [(folder, *variants[variant]) for policy, variant, folder in policy_order]
                    summary.update(schema="ps2-host-ee-pgo-scheduling-v1", attribution_only=True,
                                   scheduling_revision="effective-join-policies-v2",
                                   scheduling_policies=policies,
                                   scheduling_order=[{"policy": policy, "variant": variant, "folder": folder}
                                                     for policy, variant, folder in policy_order])
                    summary.pop("combined_order")
                    if a.observation_prior:
                        from ee_host_guest_pgo import authenticate_p29, observation_order
                        p29_hash = authenticate_p29(a.observation_prior, hashes,
                                                    summary["prior_archive_sha256"], evidence, async_reference)
                        inputs["p29_archive"] = a.observation_prior
                        hashes["p29_archive"] = p29_hash
                        observation_runs = observation_order()
                        observation_labels = {folder: (group, variant, diagnostic)
                                              for group, variant, folder, diagnostic in observation_runs}
                        policy_labels = {folder: ("observation-join", variant)
                                         for group, variant, folder, diagnostic in observation_runs}
                        arms = [(folder, *variants[variant]) for group, variant, folder, diagnostic in observation_runs]
                        summary.update(schema="ps2-host-ee-pgo-observation-v1", attribution_only=False,
                                       observation_order=[{"group": group, "variant": variant,
                                                           "folder": folder, "diagnostic": diagnostic}
                                                          for group, variant, folder, diagnostic in observation_runs],
                                       diagnostic_runs_excluded=True, cycle_equivalence_required=True)
                        summary.pop("scheduling_order")
                        if a.worker_attribution_prior:
                            from ee_host_guest_pgo import revalidate_p30, worker_attribution_order
                            recovered = revalidate_p30(a.worker_attribution_prior, hashes,
                                                       summary["prior_archive_sha256"], evidence,
                                                       async_reference, compare)
                            inputs["p30_archive"] = a.worker_attribution_prior
                            hashes["p30_archive"] = recovered["archive_sha256"]
                            worker_order = worker_attribution_order()
                            policy_labels = {folder: (policy, variant)
                                             for policy, variant, folder in worker_order}
                            observation_labels = {folder: (0, variant, "worker")
                                                  for policy, variant, folder in worker_order}
                            arms = [(folder, *variants[variant])
                                    for policy, variant, folder in worker_order]
                            summary.update(schema="ps2-host-ee-pgo-worker-attribution-v1",
                                           attribution_only=True, p30_revalidation=recovered,
                                           worker_order=[{"policy": policy, "variant": variant, "folder": folder}
                                                         for policy, variant, folder in worker_order])
                            summary.pop("observation_order")
        elif a.vu1_pgo_build:
            from vu1_ir_pgo import Vu1Pgo
            summary["schema"] = "ps2-vu1-ir-pgo-audit-v1"
            vu1 = Vu1Pgo(a, env, prior, saved, control)
            if a.vu1_thinlto_prior:
                summary["schema"] = "ps2-vu1-ir-pgo-thinlto-audit-v1"
                profile = vu1.adopt_profile(a.vu1_thinlto_prior, hashes, summary["prior_archive_sha256"])
                inputs["p25_archive"] = a.vu1_thinlto_prior
                hashes["p25_archive"] = sha(a.vu1_thinlto_prior)
            matched = vu1.build("control")
            arms = [("original", control, library), ("baseline", matched, library),
                    ("control", matched, library), ("training", None, library),
                    ("candidate", None, library)]
            if a.vu1_thinlto_prior:
                arms[3:4] = [("pgo", None, library), ("thinlto", None, library)]
        elif a.guest_pgo_capture:
            from ee_ir_pgo import GuestPgo
            summary["schema"] = "ps2-guest-ir-pgo-audit-v1"
            inputs["p10_capture"] = a.guest_pgo_capture
            hashes["p10_capture"] = sha(a.guest_pgo_capture)
            guest = GuestPgo(a, env, prior, library)
            if a.guest_thinlto_prior:
                summary["schema"] = "ps2-guest-ir-thinlto-audit-v1"
                control_library = guest.adopt_thinlto_control(a.guest_thinlto_prior, hashes)
                inputs["p22_archive"] = a.guest_thinlto_prior
                inputs["p22_control_library"] = control_library
                hashes.update({key: sha(inputs[key]) for key in ("p22_archive", "p22_control_library")})
                arms = [("original", control, library), ("baseline", control, control_library),
                        ("control", control, control_library), ("candidate", control, None)]
                if a.guest_combined_prior:
                    summary["schema"] = "ps2-guest-ir-pgo-thinlto-audit-v1"
                    merged, pgo_library, thinlto_library = guest.adopt_combined_inputs(
                        a.guest_thinlto_prior, a.guest_combined_prior, hashes)
                    inputs.update(p23_archive=a.guest_combined_prior, p22_pgo_library=pgo_library,
                                  p23_thinlto_library=thinlto_library)
                    hashes.update({key: sha(inputs[key]) for key in (
                        "p23_archive", "p22_pgo_library", "p23_thinlto_library")})
                    arms[-1:-1] = [("pgo", control, pgo_library), ("thinlto", control, thinlto_library)]
            else:
                guest.preflight()
                control_library = guest.build("control")
                training_library = None if a.guest_pgo_all else guest.build("generate")
                raw_profile = guest.root / "gameplay.profraw"
                arms = [("original", control, library), ("baseline", control, control_library),
                        ("control", control, control_library), ("training", control, training_library),
                        ("candidate", control, None)]
        else:
            arms = [("baseline", control, library), ("control", control, library),
                    ("candidate", candidate, library)]
        for name, runner, arm_library in arms:
            folder = a.out / name
            arm_env = dict(env)
            if a.scheduling_prior:
                policy, variant = policy_labels[name]
                arm_env.update(policies[policy])
                if a.observation_prior:
                    group, variant, diagnostic = observation_labels[name]
                    arm_env["PS2_RUNTIME_PROFILE"] = str(int(diagnostic == "ee"))
                    arm_env["PS2_VU1_NATIVE_OVERLAP_PROFILE"] = str(int(diagnostic == "overlap"))
                    if diagnostic == "worker":
                        arm_env["PS2_VU1_WORKER_PROFILE"] = "1"
                        arm_env["PS2_VU1_WORKER_PROFILE_WINDOW"] = (
                            f"{a.max_dispatches - 5000000},{a.max_dispatches - 500000}")
            if vu1 is not None and name == "training":
                summary["original_baseline"] = compare(a.out / "original", a.out / "baseline")
                summary["aa"] = compare(a.out / "baseline", a.out / "control")
                if not all(summary[key]["observed_equivalence"] for key in ("original_baseline", "aa")):
                    raise ValueError("VU1 PGO control equivalence failed")
                runner = vu1.build("generate")
                arm_env["LLVM_PROFILE_FILE"] = str(vu1.root / "gameplay.profraw")
            if vu1 is not None and a.vu1_thinlto_prior and name in ("pgo", "thinlto", "candidate"):
                summary["original_baseline"] = compare(a.out / "original", a.out / "baseline")
                summary["aa"] = compare(a.out / "baseline", a.out / "control")
                if not all(summary[key]["observed_equivalence"] for key in ("original_baseline", "aa")):
                    raise ValueError("VU1 ThinLTO control equivalence failed")
                if name == "candidate":
                    summary["combined_controls"] = {
                        key: compare(a.out / "baseline", a.out / key) for key in ("pgo", "thinlto")}
                    if not all(item["observed_equivalence"] for item in summary["combined_controls"].values()):
                        raise ValueError("VU1 single-variable control equivalence failed")
                mode = {"pgo": "use", "thinlto": "thinlto", "candidate": "use-thinlto"}[name]
                runner = vu1.build(mode, profile)
                if sha(runner) == sha(matched):
                    raise ValueError("VU1 candidate identical to control")
            elif vu1 is not None and name == "candidate":
                summary["training_baseline"] = compare(a.out / "baseline", a.out / "training")
                if not summary["training_baseline"]["observed_equivalence"]:
                    raise ValueError("VU1 instrumentation changed observed execution")
                profile = vu1.finish_profile(vu1.root / "gameplay.profraw")
                runner = vu1.build("use", profile)
                if sha(runner) == sha(matched):
                    raise ValueError("VU1 PGO candidate identical to control")
            a.runner = runner
            if guest is not None and name == "training":
                if a.guest_pgo_all:
                    summary["original_baseline"] = compare(a.out / "original", a.out / "baseline")
                    summary["aa"] = compare(a.out / "baseline", a.out / "control")
                    if not all(summary[key]["observed_equivalence"] for key in ("original_baseline", "aa")):
                        raise ValueError("full Clang baseline changed observed guest execution; training refused")
                    arm_library = guest.build("generate")
                arm_env["LLVM_PROFILE_FILE"] = str(raw_profile)
            if guest is not None and name == "candidate" and a.guest_thinlto_prior:
                summary["original_baseline"] = compare(a.out / "original", a.out / "baseline")
                summary["aa"] = compare(a.out / "baseline", a.out / "control")
                if not all(summary[key]["observed_equivalence"] for key in ("original_baseline", "aa")):
                    raise ValueError("ThinLTO control equivalence failed")
                if a.guest_combined_prior:
                    summary["combined_controls"] = {
                        key: compare(a.out / "baseline", a.out / key)
                        for key in ("pgo", "thinlto")}
                    if not all(item["observed_equivalence"] for item in summary["combined_controls"].values()):
                        raise ValueError("combined single-variable control equivalence failed")
                    arm_library = guest.build("use-thinlto", merged)
                else:
                    arm_library = guest.build("thinlto")
                if sha(arm_library) == sha(control_library):
                    raise ValueError("ThinLTO candidate identical to control")
            elif guest is not None and name == "candidate":
                if a.guest_pgo_all:
                    summary["training_baseline"] = compare(a.out / "baseline", a.out / "training")
                    if not summary["training_baseline"]["observed_equivalence"]:
                        raise ValueError("full IR instrumentation changed observed guest execution")
                merged = guest.finish_profile(raw_profile)
                arm_library = guest.build("use", merged)
                if sha(arm_library) == sha(control_library):
                    raise ValueError("profile-use library identical to matched control")
            print("Replay audit:", name, flush=True)
            row = run_one(a, arm_library, folder, arm_env)
            row["ee_library_sha256"] = sha(arm_library)
            row.update(arm=name, folder=name, runner_sha256=sha(runner))
            if a.scheduling_prior:
                # Preserve requested policy even if validation refuses this execution.
                row.update(policy=policy, variant=variant, scheduling=policies[policy])
                stdout_path = folder / "stdout.log"
                if stdout_path.is_file():
                    markers = ("GS async:", "VU1 deterministic first-service join:",
                               "VU1 deterministic observation join:", "VU1 join at field:",
                               "VIF1 batch VU1 launches:")
                    row["effective_policy_markers"] = [
                        line for line in stdout_path.read_text(encoding="utf-8", errors="replace").splitlines()
                        if line.startswith(markers)]
            summary["runs"].append(row)
            if row["returncode"] != 4 or not terminal_budget(folder, a.max_dispatches):
                raise ValueError(name + ": incomplete replay")
            if a.host_ee_pgo_async_prior:
                from run_gameplay_throughput import validate_gameplay, packed_target_work
                from packed_profile_compare import P6_TARGETS
                from ee_host_guest_pgo import async_reference_evidence
                join = int(arm_env["PS2_VU1_JOIN_AT_FIELD"])
                batch = int(arm_env["PS2_VIF1_BATCH_VU1_LAUNCHES"])
                first_service = int(arm_env["PS2_VU1_DETERMINISTIC_JOIN"])
                observation = int(arm_env["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"])
                row.update(validate_gameplay(folder, row, a.max_dispatches,
                                             *prior["requested_fields"], join, 1, 0, 0, False, batch, 0, 8,
                                             deterministic_join=first_service, observation_join=observation))
                stdout = (folder / "stdout.log").read_bytes()
                gs_async = any(line.startswith(b"GS async: enabled") for line in stdout.splitlines())
                if gs_async != (arm_env["PS2_GS_ASYNC"] == "1"):
                    raise ValueError(name + ": GS worker policy differs")
                if not a.scheduling_prior and row["worker"]["controller_wait_calls"]:
                    raise ValueError(name + ": unexpected deterministic controller wait")
                if a.scheduling_prior and first_service and not row["worker"]["controller_wait_calls"]:
                    raise ValueError(name + ": first-service join not exercised")
                row["iop_service"] = iop_service_evidence(stdout, a.max_dispatches, False, False)
                if row["iop_service"]["debt"] or row["script_steps"] != async_reference["script_steps"]:
                    raise ValueError(name + ": IOP debt or incomplete controller script")
                report = read_json(folder / "report.json")
                row["packed_target_work"] = packed_target_work(report, P6_TARGETS)
                row["ee_cycles"] = report["ee_cycles"]
                row["guest_instruction_attempts"] = report["guest_instruction_attempts"]
                row["fastmem"] = fastmem_evidence(stdout, "baseline")
                row["host_core"] = host_core_evidence(stdout, "unrestricted")
                if a.scheduling_prior:
                    row.update(policy=policy, variant=variant, scheduling=policies[policy])
                else:
                    group, variant = combined_labels[name]
                    row.update(group=group, variant=variant)
                row.update(async_reference_evidence(row, async_reference))
                # Ordinary P28/P29 screens retain divergent evidence.
                if a.observation_prior:
                    from ee_host_guest_pgo import observation_profile_evidence, native_overlap_diagnostic
                    row.update(group=group, diagnostic=diagnostic)
                    worker = row["worker"]
                    if (worker["submitted_jobs"] != worker["collected_jobs"] or
                            worker["controller_wait_calls"] != worker["collected_jobs"] or
                            worker["controller_poll_calls"] or worker["controller_empty_polls"]):
                        raise ValueError(name + ": observation join accounting differs")
                    if report["runtime_profile"]["enabled"] != (diagnostic == "ee") or (
                            worker["native_overlap_profile"] != (diagnostic == "overlap")):
                        raise ValueError(name + ": diagnostic policy differs")
                    check = compare(reference, folder, overlap_diagnostic=diagnostic == "overlap",
                                    worker_diagnostic=diagnostic == "worker")
                    summary["reference_comparisons"][name] = check
                    if (not check["observed_equivalence"] or not row["reference_image_match"] or
                            not row["reference_work_match"]):
                        summary["observed_equivalence"] = False
                        raise ValueError(name + ": observation reference equivalence failed")
                    if diagnostic == "ee":
                        row["attribution"] = observation_profile_evidence(folder, report)
                    elif diagnostic == "overlap":
                        row["attribution"] = native_overlap_diagnostic(worker)
                    elif diagnostic == "worker":
                        from run_gameplay_throughput import profile_attribution
                        from ee_host_guest_pgo import worker_profile_diagnostic
                        if b"[vu1] worker_profile=1" not in (folder / "stderr.log").read_bytes().splitlines():
                            raise ValueError(name + ": worker profile not enabled")
                        worker_profile_diagnostic(worker)
                        row["attribution"] = profile_attribution(folder, "vu1-profile", a.max_dispatches)
                else:
                    summary["reference_comparisons"][name] = compare(reference, folder)
                continue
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
            if a.host_ee_pgo_prior:
                group, variant = combined_labels[name]
                row.update(group=group, variant=variant)
                check = compare(reference, folder)
                summary["reference_comparisons"][name] = check
                if not check["observed_equivalence"]:
                    summary["observed_equivalence"] = False
                    raise ValueError(name + ": saved P22 reference equivalence failed")
        if a.worker_attribution_prior:
            summary["observed_equivalence"] = (
                len(summary["runs"]) == 4 and len(summary["reference_comparisons"]) == 4 and
                all(item["observed_equivalence"] for item in summary["reference_comparisons"].values()))
            if not summary["observed_equivalence"]:
                raise ValueError("worker attribution incomplete")
            if evidence["reference_sha256"] != {name: sha(reference / name)
                                                 for name in evidence["reference_sha256"]}:
                raise ValueError("P22 replay reference changed")
            if hashes != {key: sha(path) for key, path in inputs.items()}:
                raise ValueError("audit inputs changed")
        elif a.observation_prior:
            from ee_host_guest_pgo import async_group_result
            summary["combined_groups"] = []
            for group in (1, 2, 3):
                rows = {row["variant"]: row for row in summary["runs"] if row["group"] == group}
                controls = [rows["baseline"], rows["control"]]
                comparison = async_group_result(controls, rows["candidate"])
                if not comparison["performance_comparable"]:
                    raise ValueError("observation comparison not comparable")
                summary["combined_groups"].append({"group": group, "comparison": comparison})
            summary["observed_equivalence"] = (
                len(summary["runs"]) == 12 and
                all(item["observed_equivalence"] for item in summary["reference_comparisons"].values()))
            if not summary["observed_equivalence"]:
                raise ValueError("observation confirmation incomplete")
            if evidence["reference_sha256"] != {name: sha(reference / name)
                                                 for name in evidence["reference_sha256"]}:
                raise ValueError("P22 replay reference changed")
            if hashes != {key: sha(path) for key, path in inputs.items()}:
                raise ValueError("audit inputs changed")
        elif a.scheduling_prior:
            summary["policy_pairs"] = {}
            for policy in policies:
                rows = {row["variant"]: row for row in summary["runs"] if row["policy"] == policy}
                left, right = rows["baseline"], rows["candidate"]
                pair = compare(a.out / left["folder"], a.out / right["folder"])
                summary["policy_pairs"][policy] = {
                    "pair_equivalence": pair,
                    "exact_deterministic_reference": all(
                        summary["reference_comparisons"][row["folder"]]["observed_equivalence"]
                        for row in (left, right)),
                    "async_reference_images_match": all(row["reference_image_match"] for row in (left, right)),
                    "async_reference_work_matches": all(row["reference_work_match"] for row in (left, right)),
                    "vif_starts_match": left["vif1_starts"] == right["vif1_starts"],
                    "controller_wait_calls": {row["variant"]: row["worker"]["controller_wait_calls"]
                                              for row in (left, right)}}
            summary["observed_equivalence"] = all(
                result["exact_deterministic_reference"] for result in summary["policy_pairs"].values())
            if not summary["policy_pairs"]["deterministic"]["exact_deterministic_reference"]:
                raise ValueError("P27 deterministic scheduling anchor failed")
            if evidence["reference_sha256"] != {name: sha(reference / name)
                                                 for name in evidence["reference_sha256"]}:
                raise ValueError("P22 replay reference changed")
            if hashes != {key: sha(path) for key, path in inputs.items()}:
                raise ValueError("audit inputs changed")
        elif a.host_ee_pgo_async_prior:
            from ee_host_guest_pgo import async_group_result
            summary["combined_groups"] = []
            for group in (1, 2, 3):
                rows = {row["variant"]: row for row in summary["runs"] if row["group"] == group}
                controls = [rows["baseline"], rows["control"]]
                comparisons = {variant: async_group_result(controls, rows[variant])
                               for variant in ("host_pgo", "ee_pgo", "candidate")}
                summary["combined_groups"].append({"group": group, "comparisons": comparisons})
            summary["async_comparable"] = {variant: all(
                group["comparisons"][variant]["performance_comparable"]
                for group in summary["combined_groups"])
                for variant in ("host_pgo", "ee_pgo", "candidate")}
            summary["observed_equivalence"] = all(item["observed_equivalence"]
                                                  for item in summary["reference_comparisons"].values())
            if evidence["reference_sha256"] != {name: sha(reference / name)
                                                 for name in evidence["reference_sha256"]}:
                raise ValueError("P22 replay reference changed")
            if hashes != {key: sha(path) for key, path in inputs.items()}:
                raise ValueError("audit inputs changed")
        else:
            finish_deterministic(a, summary, guest, vu1, evidence if a.host_ee_pgo_prior else None,
                                 reference if a.host_ee_pgo_prior else None, hashes, inputs)
    except (OSError, KeyError, ValueError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        summary["error"] = str(error)
    return write_archive(a, summary)


def finish_deterministic(a, summary, guest, vu1, evidence, reference, hashes, inputs):
    summary["aa"] = compare(a.out / "baseline", a.out / "control")
    summary["ab"] = compare(a.out / "baseline", a.out / "candidate")
    summary["control_candidate"] = compare(a.out / "control", a.out / "candidate")
    summary["observed_equivalence"] = all(summary[key]["observed_equivalence"]
                                           for key in ("aa", "ab", "control_candidate"))
    if guest is not None:
        summary["original_baseline"] = compare(a.out / "original", a.out / "baseline")
        summary["observed_equivalence"] &= summary["original_baseline"]["observed_equivalence"]
        if not a.guest_thinlto_prior:
            summary["training_baseline"] = compare(a.out / "baseline", a.out / "training")
            summary["observed_equivalence"] &= summary["training_baseline"]["observed_equivalence"]
        if a.guest_combined_prior:
            summary["combined_comparisons"] = {
                key: compare(a.out / key, a.out / "candidate")
                for key in ("pgo", "thinlto")}
            summary["observed_equivalence"] &= all(
                item["observed_equivalence"] for item in summary["combined_comparisons"].values())
        guest.verify()
        summary["guest_pgo"] = guest.receipt
    if vu1 is not None:
        summary["observed_equivalence"] &= summary["original_baseline"]["observed_equivalence"]
        if a.vu1_thinlto_prior:
            summary["combined_comparisons"] = {
                key: compare(a.out / key, a.out / "candidate") for key in ("pgo", "thinlto")}
            summary["observed_equivalence"] &= all(
                item["observed_equivalence"] for item in summary["combined_comparisons"].values())
        else:
            summary["observed_equivalence"] &= summary["training_baseline"]["observed_equivalence"]
        vu1.verify()
        summary["vu1_pgo"] = vu1.result
    if a.host_ee_pgo_prior:
        summary["original_baseline"] = compare(a.out / "original", a.out / "baseline")
        summary["combined_groups"] = []
        for group in (1, 2, 3):
            suffix = "" if group == 1 else f"-{group}"
            baseline = a.out / ("baseline" + suffix)
            comparisons = {variant: compare(baseline, a.out / (variant + suffix))
                           for variant in ("control", "host_pgo", "ee_pgo", "candidate")}
            summary["combined_groups"].append({"group": group, "comparisons": comparisons})
        summary["observed_equivalence"] &= (
            summary["original_baseline"]["observed_equivalence"] and
            len(summary["reference_comparisons"]) == 16 and
            all(item["observed_equivalence"] for item in summary["reference_comparisons"].values()) and
            all(item["observed_equivalence"] for group in summary["combined_groups"]
                for item in group["comparisons"].values()))
        if not summary["observed_equivalence"]:
            raise ValueError("combined host/EE PGO equivalence failed")
        if evidence["reference_sha256"] != {name: sha(reference / name)
                                             for name in evidence["reference_sha256"]}:
            raise ValueError("P22 replay reference changed")
    if hashes != {key: sha(path) for key, path in inputs.items()}:
        raise ValueError("audit inputs changed")


def write_archive(a, summary):
    result = a.out / "host-pgo-audit.json"
    result.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    with zipfile.ZipFile(a.out.with_suffix(".zip"), "x", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(a.out.rglob("*")):
            if path.is_file() and (not (path.is_relative_to(a.out / "guest-ir-pgo") or
                                      path.is_relative_to(a.out / "vu1-ir-pgo")) or
                    path.suffix in (".log", ".json", ".profraw", ".profdata") or
                    path.name in ("probe.ll", "probe-use.ll", "targets.c")):
                archive.write(path, path.relative_to(a.out).as_posix())
    print("Replay audit archive:", a.out.with_suffix(".zip"), flush=True)
    return int(summary["error"] is not None)


if __name__ == "__main__":
    raise SystemExit(main())
