#!/usr/bin/env python3
"""Matched baseline/deduplicated native runner replay; never updates EE caches."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def validate_raster_library(profile, elf):
    name = ("game-translated.dll" if os.name == "nt" else
            "libgame-translated.dylib" if sys.platform == "darwin" else
            "libgame-translated.so")
    library = profile / name
    translation = read_json(profile / "translation-cache.json")
    inputs = translation.get("inputs", {})
    digest = sha(library)
    if (inputs.get("ELF") != sha(elf) or
            inputs.get("native_alu_certificate_mode") != hashlib.sha256(b"0").hexdigest() or
            translation.get("emit_opt") != 5 or translation.get("library_sha256") != digest):
        raise ValueError("raster comparison requires authenticated production O5 library")
    return library, library, {"baseline": digest, "dedup": digest}


def validate_cadence_outputs(directory, marker, baseline_value, candidate_value, asynchronous=False):
    """A host-only cadence change must retain the full terminal report and image."""
    reports, images = {}, {}
    pattern = rb"(?m)^" + re.escape(marker) + rb"([0-9]+)\r?$"
    for arm in ("baseline", "control", "dedup"):
        folder = directory / arm
        expected = candidate_value if arm == "dedup" else baseline_value
        markers = re.findall(pattern, (folder / "stdout.log").read_bytes())
        if markers != [expected]:
            raise ValueError("missing or incorrect cadence marker: " + arm)
        report = read_json(folder / "report.json")
        if asynchronous:
            from replay_ee_graphics_profile import normalize
            if report["vu1_worker"]["enabled"] is not True or not report["vu1_worker"]["collected_jobs"]:
                raise ValueError("asynchronous VU1 worker not exercised: " + arm)
            reports[arm] = normalize(report)
        else:
            reports[arm] = report
        images[arm] = sha(folder / "gs-webgpu.ppm")
    if any(report != reports["baseline"] for report in reports.values()):
        raise ValueError("cadence changed terminal report")
    if len(set(images.values())) != 1:
        raise ValueError("cadence changed terminal image")
    return {"terminal_reports_match": True, "host_timing_normalized": asynchronous,
            "image_sha256": images["baseline"]}


def late_execution_window(stderr, limit, begin=27500000, require_presents=False):
    """Measure guest fields, dispatch throughput and actual successful presents separately."""
    pattern = re.compile(
        rb"(?m)^EE progress: dispatched=(\d+) pc=0x[0-9a-fA-F]+ "
        rb"elapsed_ms=([0-9.]+) [^\r\n]* fields=(\d+)\r?$")
    raw = stderr.read_bytes()
    rows = [(int(d), float(ms), int(f)) for d, ms, f in pattern.findall(raw)]
    if not 0 < begin < limit:
        raise ValueError("invalid late execution window")
    if any(b[0] <= a[0] or b[1] < a[1] or b[2] < a[2]
           for a, b in zip(rows, rows[1:])):
        raise ValueError("non-monotonic progress samples")
    inside = [row for row in rows if begin <= row[0] <= limit]
    if (len(inside) < 2 or inside[0][0] - begin > 16384 or
            limit - inside[-1][0] > 16384):
        raise ValueError("late execution progress does not cover requested window")
    a, b = inside[0], inside[-1]
    seconds = (b[1] - a[1]) / 1000
    if seconds <= 0 or b[2] <= a[2]:
        raise ValueError("late execution window has no elapsed time or guest fields")
    result = {"start_dispatch": a[0], "end_dispatch": b[0], "seconds": seconds,
              "guest_fields": b[2] - a[2], "guest_fields_per_second": (b[2] - a[2]) / seconds,
              "dispatches_per_second": (b[0] - a[0]) / seconds}
    if require_presents:
        presents = [(int(d), int(n)) for d, n in re.findall(
            rb"(?m)^EE progress presents: dispatched=(\d+) presents=(\d+)\r?$", raw)]
        if ([d for d, _ in presents] != [d for d, _, _ in rows] or
                any(b[1] < a[1] for a, b in zip(presents, presents[1:]))):
            raise ValueError("missing or non-monotonic presentation progress")
        counts = dict(presents)
        count = counts[b[0]] - counts[a[0]]
        result.update(presents=count, presents_per_second=count / seconds)
    return result


def execution_report_digest(report, asynchronous):
    if asynchronous:
        from replay_ee_graphics_profile import normalize
        report = normalize(report)
    return hashlib.sha256(json.dumps(
        report, sort_keys=True, separators=(",", ":")).encode("utf-8")).hexdigest()


def validate_trace_stride_outputs(directory):
    return validate_cadence_outputs(directory, b"EE dispatch trace stride mask: ", b"0", b"1")


def validate_vif1_code_commit_outputs(directory):
    return validate_cadence_outputs(directory, b"VIF1 skip unchanged code commit: ", b"0", b"1")


def validate_disabled_scope_outputs(directory):
    return validate_cadence_outputs(directory, b"EE skip disabled profile scopes: ", b"0", b"1")


def validate_report_clock_outputs(directory, asynchronous=False):
    return validate_cadence_outputs(directory, b"EE report clock stride: ", b"1", b"256",
                                    asynchronous=asynchronous)


def validate_combined_host_outputs(directory):
    clock = validate_report_clock_outputs(directory)
    scope = validate_disabled_scope_outputs(directory)
    for marker in (b"EE dispatch trace stride mask: ",
                   b"VIF1 skip unchanged code commit: "):
        validate_cadence_outputs(directory, marker, b"0", b"0")
    return {"clock": clock, "scopes": scope, "other_pilots_disabled": True}


def validate_raster_outputs(directory, tile8=False, async_raster=False, lean=False, early_depth=False, bilinear_coords=False, plot_address_cache=False, gpu_regular_timestamps_off=False, raster_dense_workgroup=False, gs_packed_direct=False):
    """Require actual pipeline selection and identical terminal outputs."""
    arms = ("baseline", "control", "dedup")
    results = {}
    for arm in arms:
        folder = directory / arm
        expected = "1" if arm == "dedup" and not tile8 and not lean and not early_depth and not bilinear_coords and not plot_address_cache and not gpu_regular_timestamps_off and not raster_dense_workgroup and not gs_packed_direct else "0"
        log = (folder / "stderr.log").read_bytes()
        markers = re.findall(rb"(?m)^\[gpu\] raster lazy_setup=([01])\r?$", log)
        if not markers or any(value.decode("ascii") != expected for value in markers):
            raise ValueError("missing or inconsistent raster lazy_setup marker: " + arm)
        if early_depth:
            depth = b"1" if arm == "dedup" else b"0"
            depths = re.findall(rb"(?m)^\[gpu\] raster early_depth=([01])\r?$", log)
            if not depths or any(value != depth for value in depths):
                raise ValueError("missing or inconsistent raster early_depth marker: " + arm)
        if bilinear_coords:
            coords = b"1" if arm == "dedup" else b"0"
            markers = re.findall(rb"(?m)^\[gpu\] raster bilinear_coords=([01])\r?$", log)
            if not markers or any(value != coords for value in markers):
                raise ValueError("missing or inconsistent raster bilinear_coords marker: " + arm)
            depths = re.findall(rb"(?m)^\[gpu\] raster early_depth=([01])\r?$", log)
            if not depths or any(value != b"0" for value in depths):
                raise ValueError("early-depth must be disabled: " + arm)
        if plot_address_cache:
            cache = b"1" if arm == "dedup" else b"0"
            for marker, value in ((b"plot_address_cache", cache),
                                  (b"early_depth", b"0"),
                                  (b"bilinear_coords", b"0")):
                values = re.findall(rb"(?m)^\[gpu\] raster " + marker + rb"=([01])\r?$", log)
                if not values or any(item != value for item in values):
                    raise ValueError("missing or inconsistent raster " + marker.decode("ascii") + " marker: " + arm)
        if gpu_regular_timestamps_off:
            expected_regular = b"0" if arm == "dedup" else b"1"
            settings = re.findall(rb"(?m)^\[gpu\] regular_timestamps=([01]) supported=([01])\r?$", log)
            if not settings or any(item != (expected_regular, b"1") for item in settings):
                raise ValueError("regular timestamp mode not confirmed: " + arm)
            for marker in (b"early_depth", b"bilinear_coords", b"plot_address_cache"):
                values = re.findall(rb"(?m)^\[gpu\] raster " + marker + rb"=([01])\r?$", log)
                if not values or any(item != b"0" for item in values):
                    raise ValueError("other raster optimization active: " + arm)
            summaries = re.findall(
                rb"(?m)^\[gpu\] regular timestamp summary: passes=(\d+) submitted=(\d+) completed=(\d+) failures=(\d+) detail_passes=(\d+)\r?$", log)
            if not summaries:
                raise ValueError("missing regular timestamp summary: " + arm)
            passes, submitted, completed, failures, detail_passes = map(int, summaries[-1])
            if (passes == 0 or detail_passes != 0 or failures != 0 or
                    (arm == "dedup" and (submitted != 0 or completed != 0)) or
                    (arm != "dedup" and not (0 < completed <= submitted <= passes))):
                raise ValueError("unexpected regular timestamp counters: " + arm)
        if raster_dense_workgroup:
            dense_mode = b"1" if arm == "dedup" else b"0"
            for marker, value in ((b"dense_workgroup", dense_mode), (b"early_depth", b"0"),
                                  (b"bilinear_coords", b"0"), (b"plot_address_cache", b"0")):
                values = re.findall(rb"(?m)^\[gpu\] raster " + marker + rb"=([01])\r?$", log)
                if not values or any(item != value for item in values):
                    raise ValueError("missing or inconsistent raster " + marker.decode("ascii") + " marker: " + arm)
            summaries = re.findall(rb"(?m)^\[gpu\] raster dense summary: regular=(\d+) dense=(\d+)\r?$", log)
            if not summaries:
                raise ValueError("missing dense raster summary: " + arm)
            regular_count, dense_count = map(int, summaries[-1])
            if regular_count == 0 or ((dense_count > 0) != (arm == "dedup")):
                raise ValueError("unexpected dense raster dispatch count: " + arm)
        if gs_packed_direct:
            direct = b"1" if arm == "dedup" else b"0"
            modes = re.findall(rb"(?m)^\[gpu\] gs packed_direct=([01])\r?$", log)
            if not modes or any(value != direct for value in modes):
                raise ValueError("missing or inconsistent GS packed-direct marker: " + arm)
            for marker in (b"early_depth", b"bilinear_coords", b"plot_address_cache", b"dense_workgroup"):
                values = re.findall(rb"(?m)^\[gpu\] raster " + marker + rb"=([01])\r?$", log)
                if not values or any(value != b"0" for value in values):
                    raise ValueError("other raster optimization active: " + arm)
        if tile8 or early_depth or bilinear_coords or plot_address_cache or gpu_regular_timestamps_off or raster_dense_workgroup or gs_packed_direct:
            size = b"8" if tile8 and arm == "dedup" else b"16"
            sizes = re.findall(rb"(?m)^\[gpu\] raster workgroup=(\d+)x(\d+) \((\d+)x(\d+) CPU tiles\)\r?$", log)
            if not sizes or any(entry != (size,) * 4 for entry in sizes):
                raise ValueError("missing or inconsistent raster tile marker: " + arm)
        results[arm] = {
            "lazy_setup": expected,
            **({"tile": int(size), "workgroup": int(size)} if tile8 or early_depth or bilinear_coords or plot_address_cache or gpu_regular_timestamps_off or raster_dense_workgroup or gs_packed_direct else {}),
            **({"early_depth": int(depth)} if early_depth else {}),
            **({"bilinear_coords": int(coords)} if bilinear_coords else {}),
            **({"plot_address_cache": int(cache)} if plot_address_cache else {}),
            **({"regular_timestamps": int(expected_regular), "timestamp_passes": passes,
                "timestamp_submitted": submitted, "timestamp_completed": completed,
                "timestamp_failures": failures} if gpu_regular_timestamps_off else {}),
            **({"dense_workgroup": int(dense_mode), "regular_raster_dispatches": regular_count,
                "dense_raster_dispatches": dense_count} if raster_dense_workgroup else {}),
            **({"gs_packed_direct": int(direct)} if gs_packed_direct else {}),
            "report_sha256": sha(folder / "report.json"),
            "image_sha256": sha(folder / "gs-webgpu.ppm"),
        }
    if raster_dense_workgroup:
        totals = {item["regular_raster_dispatches"] + item["dense_raster_dispatches"]
                  for item in results.values()}
        if len(totals) != 1:
            raise ValueError("raster dispatch totals differ")
    if async_raster:
        # Reuse the established graphics replay normalization. Remove only
        # host profiling data, never guest or worker execution counts.
        from replay_ee_graphics_profile import normalize
        for arm in arms:
            report = read_json(directory / arm / "report.json")
            normalized = normalize(report)
            if lean:
                # These host-only collectors are the deliberate difference
                # in this experiment. Keep all other state/counters intact.
                normalized.pop("m2_runtime")
                worker = normalized["vu1_worker"]
                for key in ("native_overlap_profile", "ee_native_overlap_intervals",
                            "ee_native_pending_boundaries", "ee_native_completed_at_entry",
                            "ee_native_completed_at_exit"):
                    worker.pop(key)
            results[arm]["normalized_report_sha256"] = hashlib.sha256(
                json.dumps(normalized, sort_keys=True, separators=(",", ":")).encode("utf-8")
            ).hexdigest()
        report_key = "normalized_report_sha256"
    elif lean:
        # Synchronous lean mode changes only the optional EE hotspot
        # collector and host timing. Require all remaining report fields,
        # including worker and architectural counters, to match exactly.
        for arm in arms:
            report = read_json(directory / arm / "report.json")
            report.pop("m2_runtime")
            results[arm]["normalized_report_sha256"] = hashlib.sha256(
                json.dumps(report, sort_keys=True, separators=(",", ":")).encode("utf-8")
            ).hexdigest()
        report_key = "normalized_report_sha256"
    else:
        report_key = "report_sha256"
    if any(results[arm][key] != results["baseline"][key]
           for arm in arms for key in (report_key, "image_sha256")):
        raise ValueError("raster replay terminal report or image differs")
    return results


LEAN_DIAGNOSTICS = {
    "hotspots": "PS2_REPORT_HOTSPOTS",
    "boundary": "PS2_REPORT_BOUNDARY_TIMING",
    "overlap": "PS2_VU1_NATIVE_OVERLAP_PROFILE",
}


def lean_overrides(component):
    return {key: "0" for name, key in LEAN_DIAGNOSTICS.items()
            if component == "all" or component == name}


def report_options(path):
    # The runner prints this startup marker before guest execution.
    pattern = re.compile(rb"^EE report options: hotspots=([01]) boundary_timing=([01]) ")
    with path.open("rb") as stream:
        for line in stream:
            match = pattern.match(line)
            if match:
                return {"hotspots": match[1] == b"1", "boundary": match[2] == b"1"}
    raise ValueError("missing report options marker: " + str(path))


GRAPHICS_WORKLOAD_KEYS = (
    "gs_fields_started", "m2_gif_gs", "m2_gif_paths", "m2_vif1_producer",
    "m2_gs_presentation", "m2_iop_sio2",
)
VU1_WORKLOAD_KEYS = ("enabled", "programs", "native_runs", "native_pairs", "interpreter_fallbacks")


def async_workload_evidence(directory):
    """Diagnostic graphics workload comparison, not architectural equality."""
    arms = ("baseline", "control", "dedup")
    reports = {arm: read_json(directory / arm / "report.json") for arm in arms}
    evidence = {}
    for arm, report in reports.items():
        payload = {key: report[key] for key in GRAPHICS_WORKLOAD_KEYS}
        payload["vu1_aot"] = {key: report["vu1_aot"][key] for key in VU1_WORKLOAD_KEYS}
        evidence[arm] = {
            "graphics_workload_sha256": hashlib.sha256(
                json.dumps(payload, sort_keys=True, separators=(",", ":")).encode("utf-8")
            ).hexdigest(),
            "image_sha256": sha(directory / arm / "gs-webgpu.ppm"),
            "guest_fields": report["gs_fields_started"],
            "dispatches": report["dispatches"],
            "guest_instruction_attempts": report["guest_instruction_attempts"],
            "vu1": payload["vu1_aot"],
            "hotspots_enabled": report["m2_runtime"]["enabled"],
            "overlap_enabled": report["vu1_worker"]["native_overlap_profile"],
        }
    keys = ("graphics_workload_sha256", "image_sha256")
    return {"arms": evidence, "graphics_workload_and_final_image_match": all(
        evidence[arm][key] == evidence["baseline"][key]
        for arm in arms for key in keys),
        "architectural_equivalence_proven": False}


def validate_libraries(profile, experiment, elf):
    name = ("game-translated.dll" if os.name == "nt" else
            "libgame-translated.dylib" if sys.platform == "darwin" else
            "libgame-translated.so")
    baseline, candidate = profile / name, experiment / name
    translation = read_json(profile / "translation-cache.json")
    plans = [path for path in (experiment / "dedup-plan.json", experiment / "size-plan.json", experiment / "helper-plan.json") if path.is_file()]
    if len(plans) != 1:
        raise ValueError("expected one experiment plan")
    plan = read_json(plans[0])
    inputs = translation.get("inputs", {})
    if inputs.get("ELF") != sha(elf):
        raise ValueError("boot ELF differs from baseline translation provenance")
    if inputs.get("native_alu_certificate_mode") != hashlib.sha256(b"0").hexdigest():
        raise ValueError("baseline must have native ALU certificates disabled")
    if (plan.get("mode") not in ("experimental_owner_coalescing", "experimental_selective_native_size", "experimental_shared_observation", "experimental_shared_counter", "experimental_shared_quadword", "experimental_shared_cop1_mul", "experimental_shared_cop1_add", "experimental_selective_scalar_memory", "experimental_expanded_scalar_memory", "experimental_shared_scalar_memory", "experimental_residual_shared_scalar", "experimental_selective_alignment_merge", "experimental_expanded_alignment_merge", "experimental_selective_entry_rotation", "experimental_expanded_entry_rotation", "experimental_single_use_fmac_inline", "experimental_vector_discard", "experimental_hot_o3", "experimental_counter_tail", "experimental_execution_residency", "experimental_execution_state_memory", "experimental_execution_block_chain", "experimental_execution_execution_combined", "experimental_execution_source_cop1", "experimental_execution_source_vu0", "experimental_execution_source_accounting", "experimental_execution_source_combined") or
            not plan.get("runtime_validation_required") or
            plan.get("metadata_sha256") != translation.get("metadata_sha256")):
        raise ValueError("experiment and normal translation metadata do not match")
    hashes = {"baseline": sha(baseline), "dedup": sha(candidate)}
    if (hashes["baseline"] != translation.get("library_sha256") or
            hashes["dedup"] != plan.get("linked_library_sha256") or
            candidate.stat().st_size != plan.get("linked_library_bytes")):
        raise ValueError("library identity differs from recorded manifest")
    if (plan.get("mode") in ("experimental_single_use_fmac_inline", "experimental_vector_discard", "experimental_hot_o3", "experimental_counter_tail", "experimental_execution_residency", "experimental_execution_state_memory", "experimental_execution_block_chain", "experimental_execution_execution_combined", "experimental_execution_source_cop1", "experimental_execution_source_vu0", "experimental_execution_source_accounting", "experimental_execution_source_combined") and
            plan.get("baseline_library_sha256") != hashes["baseline"]):
        raise ValueError("EE optimization pilot baseline library differs")
    if baseline.resolve() == candidate.resolve() or hashes["baseline"] == hashes["dedup"]:
        raise ValueError("two distinct verified native libraries required")
    return baseline, candidate, hashes


def validate_source_libraries(profile, experiment, elf, receipt_path):
    """Authenticate a separately regenerated O5 image, not an overlay."""
    receipt = read_json(receipt_path)
    translation_path = profile / "translation-cache.json"
    translation = read_json(translation_path)
    baseline = profile / "game-translated.dll"
    candidate = experiment / baseline.name
    meta = experiment / "ir" / "ee_functions.json"
    baseline_objects = profile / "objects" / "objects.json"
    candidate_objects = experiment / "objects" / "objects.json"
    hashes = {"baseline": sha(baseline), "dedup": sha(candidate)}
    rows = receipt["modules"]
    before = {row["module"]: row["before_sha256"] for row in rows}
    after = {row["module"]: row["after_sha256"] for row in rows}
    if (receipt.get("schema") != "ee-source-lowering-comparison-v1" or
            receipt.get("stage") != "linked_o5_candidate" or
            receipt.get("profile") != 5 or receipt.get("error") or
            receipt.get("runtime_validation_required") is not True or
            receipt.get("retail_replay_performed") is not False or
            receipt["elf_sha256"] != sha(elf) or
            translation["inputs"]["ELF"] != receipt["elf_sha256"] or
            translation["inputs"]["native_alu_certificate_mode"] !=
            hashlib.sha256(b"0").hexdigest() or translation["emit_opt"] != 5 or
            sha(translation_path) != receipt["baseline_translation_sha256"] or
            translation["metadata_sha256"] != receipt["baseline_metadata_sha256"] or
            sha(meta) != receipt["candidate_metadata_sha256"] or
            sha(baseline_objects) != receipt["baseline_object_manifest_sha256"] or
            sha(candidate_objects) != receipt["candidate_object_manifest_sha256"] or
            any(receipt["ownership_changes"].values()) or receipt["guest_pc_changes"] or
            len(before) != len(rows) or len(rows) != receipt["functions"] or
            before != translation["ir_hashes"] or after != receipt["candidate_ir_hashes"] or
            hashes["baseline"] != translation["library_sha256"] or
            hashes["baseline"] != receipt["baseline_library"]["sha256"] or
            hashes["dedup"] != receipt["candidate_library"]["sha256"] or
            baseline.stat().st_size != receipt["baseline_library"]["bytes"] or
            candidate.stat().st_size != receipt["candidate_library"]["bytes"] or
            baseline.resolve() == candidate.resolve() or hashes["baseline"] == hashes["dedup"]):
        raise ValueError("source-lowering replay provenance differs")
    for manifest_path in (baseline_objects, candidate_objects):
        manifest = read_json(manifest_path)
        if (not manifest.get("complete") or manifest.get("optimization_level") != 5 or
                any(manifest.get(key) != value for key, value in receipt["native_target"].items())):
            raise ValueError("source-lowering replay native profile differs")
    return baseline, candidate, hashes


def validate_source_reference(prior, profile, candidate, baseline, hashes, expected_sha):
    """An accepted mixed-profile image is an independent reference arm."""
    parent = read_json(prior / "helper-plan.json")
    translation = read_json(profile / "translation-cache.json")
    library = prior / candidate.name
    digest = sha(library)
    if (parent.get("mode") != "experimental_expanded_entry_rotation" or
            parent.get("metadata_sha256") != translation["metadata_sha256"] or
            parent.get("native_target") != read_json(profile / "objects" / "objects.json")["native_target"] or
            parent.get("linked_library_sha256") != digest or
            parent.get("linked_library_bytes") != library.stat().st_size or
            digest != expected_sha or digest in hashes.values() or
            library.resolve() in (baseline.resolve(), candidate.resolve())):
        raise ValueError("accepted source-lowering reference image differs")
    return library, digest


def validate_prior(experiment, prior, candidate, baseline, hashes):
    """Verify the immediate parent of a cumulative helper experiment."""
    current = read_json(experiment / "helper-plan.json")
    parent = read_json(prior / "helper-plan.json")
    library = prior / candidate.name
    digest = sha(library)
    parent_modes = {"experimental_shared_counter": "experimental_shared_observation",
                    "experimental_shared_quadword": "experimental_shared_counter",
                    "experimental_shared_cop1_mul": "experimental_shared_quadword",
                    "experimental_shared_cop1_add": "experimental_shared_cop1_mul",
                    "experimental_selective_scalar_memory": "experimental_shared_cop1_add",
                    "experimental_expanded_scalar_memory": "experimental_selective_scalar_memory",
                    "experimental_shared_scalar_memory": "experimental_expanded_scalar_memory",
                    "experimental_residual_shared_scalar": "experimental_shared_scalar_memory",
                    "experimental_selective_alignment_merge": "experimental_residual_shared_scalar",
                    "experimental_expanded_alignment_merge": "experimental_selective_alignment_merge",
                    "experimental_selective_entry_rotation": "experimental_expanded_alignment_merge",
                    "experimental_expanded_entry_rotation": "experimental_selective_entry_rotation"}
    if (current.get("mode") not in parent_modes or
            parent.get("mode") != parent_modes.get(current.get("mode")) or
            not parent.get("runtime_validation_required") or
            parent.get("metadata_sha256") != current.get("metadata_sha256") or
            parent.get("native_target") != current.get("native_target") or
            current.get("source_manifest_sha256") != sha(prior / "objects" / "objects.json") or
            current.get("prior_library_sha256") != digest or
            parent.get("linked_library_sha256") != digest or
            parent.get("linked_library_bytes") != library.stat().st_size or
            library.resolve() in (candidate.resolve(), baseline.resolve()) or
            digest in hashes.values()):
        raise ValueError("prior image does not match helper experiment provenance")
    return library, digest


def record_count(path):
    count = 0
    footer = None
    with path.open(encoding="utf-8", errors="replace") as stream:
        for line in stream:
            if line.startswith("PAD0 input: "):
                fields = line.split()[2:]
                if (footer is not None or len(fields) != 10 or
                        not all(field.isdecimal() for field in fields) or
                        int(fields[0]) != count + 1):
                    raise ValueError("invalid PAD0 record sequence")
                count += 1
            elif line.startswith("PAD0 input summary: record "):
                match = re.fullmatch(r"PAD0 input summary: record (\d+)\s*", line)
                if not match or footer is not None:
                    raise ValueError("invalid PAD0 record footer")
                footer = int(match[1])
    if count == 0 or count != footer:
        raise ValueError("baseline did not finish a complete nonempty PAD0 recording")
    return count


def replay_summary(path):
    result = None
    with path.open(encoding="utf-8", errors="replace") as stream:
        for line in stream:
            match = re.fullmatch(
                r"PAD0 input summary: replay consumed=(\d+) total=(\d+) valid=([01])\s*", line)
            if match:
                result = {"consumed": int(match[1]), "total": int(match[2]),
                          "valid": match[3] == "1"}
    return result


def trace_comparison(left, right):
    """Compare sampled transitions without interpreting missing samples as equality."""
    pattern = re.compile(r"dispatch=(\d+) pc=(0x[0-9a-fA-F]+) -> (0x[0-9a-fA-F]+) reason=(\w+)\((\d+)\) status=(\d+)")
    def read(path):
        result = {}
        with path.open(encoding="utf-8", errors="replace") as stream:
            for line in stream:
                match = pattern.match(line)
                if match:
                    result[int(match[1])] = list(match.groups()[1:])
        return result
    a, b = read(left), read(right)
    common = a.keys() & b.keys()
    mismatches = [index for index in common if a[index] != b[index]]
    presence = a.keys() ^ b.keys()
    first = min(mismatches, default=None)
    return {"common_samples": len(common), "different_common_samples": len(mismatches),
            "first_different_dispatch": first,
            "first_different_left": a[first] if first is not None else None,
            "first_different_right": b[first] if first is not None else None,
            "first_unpaired_dispatch": min(presence, default=None),
            "unpaired_samples": len(presence)}


def terminal_budget(directory, limit):
    path = directory / "report.json"
    if not path.is_file():
        return False
    report = read_json(path)
    return report.get("snapshot_kind") == "stopped" and report.get("dispatches") == limit


def replay_environment(root):
    env = os.environ.copy()
    # Match the P40 preset's core runtime options, while leaving opt-in
    # memory/IOP/diagnostic choices from the caller intact.
    env.update({
        "PS2_SPEED_PERCENT": "0", "PS2_HOST_AUDIO": "0",
        "PS2_TRACE_BUFFERED": "1", "PS2_REPORT_SNAPSHOT_MS": "2000",
        "PS2_REPORT_PROGRESS_EVERY": "8192", "PS2_DISPATCH_TRACE_EVERY": "1024",
        "PS2_WINDOW_PUMP_STRIDE": "64", "PS2_EE_DIRECT_DISPATCH": "1",
        "PS2_VU1_ASYNC": "1", "PS2_GS_ASYNC": "1", "PS2_GS_GPU_VRAM": "1",
        "PS2_VU1_JOIN_AT_FIELD": "1",
        "PS2_VU1_BACKGROUND_POLL_STRIDE": "1",
        "PS2_VIF1_PREPARE_NARROW_UNPACK": "0",
        "PS2_VIF1_REUSE_STAGED_CODE": "0",
        "PS2_VIF1_BATCH_VU1_LAUNCHES": "0",
        "PS2_VIF1_BATCH_VU1_LIMIT": "8",
        "PS2_VIF1_BATCH_VU1_PROBE": "0",
        "PS2_VIF1_LAUNCH_SUFFIX_PROFILE": "0",
        "PS2_GIF_IMAGE_DIGEST": "0", "PS2_NATIVE_ALU_CERTIFICATES": "0",
        "PS2_SCALE": "1",
    })
    env.setdefault("PS2_RUNTIME_PROFILE", "1")
    env.setdefault("PS2_IDLE_SKIP", "1")
    env.setdefault("PS2_RTC_FIXED_UTC", "1167609600")
    env.setdefault("PS2_VU1_AOT", str(root / "build" / "vu1-native-v20"))
    for key in ("PS2_PAD0_CROSS_FIRST_POLL", "PS2_PAD0_CROSS_POLL_COUNT",
                "PS2_PAD0_SCRIPT", "PS2_PAD0_RECORD", "PS2_PAD0_REPLAY",
                "PS2_VU1_AOT_CAPTURE", "PS2_VU1_AOT_CAPTURE_MISSES",
                "PS2_IOP_AOT_CAPTURE", "PS2_IOP_AOT_BUILD_OUT"):
        env.pop(key, None)
    return env


def run_one(args, library, directory, env, *, trace=True):
    directory.mkdir()
    command = [str(args.runner), str(args.elf), str(library),
               "--disc-folder=" + str(args.disc),
               "--hle-startup", "--kseg-ram", "--memcard-discard-writes",
               "--ee-clock=reference-compat", "--loop-budget=1000000",
               "--loop-yield-resumes=16", "--sif-poll-limit=2048",
               f"--max-dispatches={args.max_dispatches}",
               "--report=" + str(directory / "report.json"),
               "--gs-webgpu-snapshot=" + str(directory / "gs-webgpu.ppm"),
               "--gs-webgpu-window", "--speed-percent=0"]
    if trace:
        command.insert(command.index(f"--max-dispatches={args.max_dispatches}") + 1, "--trace")
    start = time.monotonic()
    with (directory / "stdout.log").open("wb") as out, (directory / "stderr.log").open("wb") as err:
        try:
            result = subprocess.run(command, env=env, stdout=out, stderr=err,
                                    timeout=args.timeout_seconds, check=False)
            code = result.returncode
        except subprocess.TimeoutExpired:
            code = None
    return {"command": command, "returncode": code, "wall_seconds": time.monotonic() - start,
            "report_present": (directory / "report.json").is_file()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runner", type=Path, required=True)
    parser.add_argument("--elf", type=Path, required=True)
    parser.add_argument("--disc", type=Path, required=True)
    parser.add_argument("--profile", type=Path, required=True)
    variant = parser.add_mutually_exclusive_group(required=True)
    variant.add_argument("--experiment", type=Path)
    variant.add_argument("--successor-links-only", action="store_true",
                         help="compare native successor links with identical scheduler boundaries")
    variant.add_argument("--vu1-runner-only", action="store_true",
                         help="compare matched static VU1 inventories with the same EE DLL")
    parser.add_argument("--source-execution-check", action="store_true")
    parser.add_argument("--async-source-execution", action="store_true",
                        help="strict asynchronous source replay with matched PAD and traces")
    parser.add_argument("--with-successor-links", action="store_true")
    parser.add_argument("--candidate-runner", type=Path)
    parser.add_argument("--vu1-control-receipt", type=Path)
    parser.add_argument("--vu1-candidate-receipt", type=Path)
    variant.add_argument("--event-budget-only", action="store_true",
                         help="compare the same production DLL with exact clock-offset reuse")
    parser.add_argument("--execution-check", action="store_true",
                        help="require exact P5n terminal reports, image and native execution")
    parser.add_argument("--with-event-budget-reuse", action="store_true",
                        help="enable clock-offset reuse only in an execution-check candidate")
    variant.add_argument("--trace-stride-mask", action="store_true",
                         help="compare exact modulo/mask cadence on the same O5 DLL")
    variant.add_argument("--vif1-code-commit", action="store_true",
                         help="compare full VIF1 publication against unchanged code-bank copy elision")
    variant.add_argument("--skip-disabled-profile-scopes", action="store_true",
                         help="compare construction vs bypass of inactive runner scopes")
    variant.add_argument("--iop-ready-cache-reuse", action="store_true",
                         help="compare ready-cache reuse across non-mutating IOP syscalls")
    variant.add_argument("--combined-host", action="store_true",
                         help="compare report clock stride 256 and disabled scope bypass together")
    variant.add_argument("--report-clock-stride", action="store_true",
                         help="compare report deadline polling every 1 vs 256 boundary visits")
    variant.add_argument("--raster-lazy-setup", action="store_true",
                         help="compare 0/1 on the same verified O5 DLL and runner")
    variant.add_argument("--raster-tile8", action="store_true",
                         help="compare 16/16 vs 8/8 tiles/workgroups with lazy setup off")
    variant.add_argument("--raster-early-depth", action="store_true",
                         help="compare early triangle depth rejection on lean synchronous runs")
    variant.add_argument("--raster-bilinear-coords", action="store_true",
                         help="compare shared wrapped coordinates for bilinear sampling")
    variant.add_argument("--raster-plot-address-cache", action="store_true",
                         help="compare per-invocation framebuffer/depth address reuse")
    variant.add_argument("--gpu-regular-timestamps-off", action="store_true",
                         help="compare disabling normal GPU pass timestamp queries; retain F7 support")
    variant.add_argument("--raster-dense-workgroup", action="store_true",
                         help="use 4x4 GPU groups only for dense, low-tile-count 16x16 batches")
    variant.add_argument("--gs-packed-direct", action="store_true",
                         help="compare direct packed GS vertex/color/texture dispatch")
    variant.add_argument("--async-lean", action="store_true",
                         help="screen cost of optional EE report and VU1 overlap diagnostics")
    variant.add_argument("--sync-lean", action="store_true",
                         help="strict matched validation of EE report diagnostics off")
    parser.add_argument("--recording", type=Path,
                        help="replay an existing complete PAD0 record for every arm")
    parser.add_argument("--async-report-clock", action="store_true",
                        help="strict asynchronous report-clock replay; record baseline if no recording supplied")
    parser.add_argument("--async-raster", action="store_true",
                        help="diagnostic tile8 comparison using asynchronous GS and VU1")
    parser.add_argument("--lean-component", choices=("all", "hotspots", "boundary", "overlap"),
                        help="with --async-lean, disable only this collector (default: all)")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--prior-experiment", type=Path,
                        help="also replay the verified immediate helper-experiment parent")
    parser.add_argument("--source-comparison", type=Path,
                        help="linked source-lowering comparison receipt instead of overlay plan")
    parser.add_argument("--prior-source-comparison", type=Path,
                        help="receipt for the previous correctness-validated source O5 candidate")
    parser.add_argument("--reference-sha256",
                        help="accepted mixed-profile reference DLL SHA-256 for source comparison")
    parser.add_argument("--control", action="store_true",
                        help="Replay the recording on the original DLL before testing dedup")
    parser.add_argument("--sync", action="store_true",
                        help="Disable async VU1 and GS for all three runs")
    parser.add_argument("--max-dispatches", type=int, default=40000000)
    parser.add_argument("--timeout-seconds", type=int, default=600)
    args = parser.parse_args()
    for key in ("runner", "elf", "disc", "profile", "experiment", "output", "recording",
                "candidate_runner", "vu1_control_receipt", "vu1_candidate_receipt"):
        value = getattr(args, key)
        if value is not None:
            setattr(args, key, value.resolve())
    try:
        prior_dir = args.prior_experiment.resolve() if args.prior_experiment else None
        cadence_mode = (args.trace_stride_mask or args.report_clock_stride or
                        args.skip_disabled_profile_scopes or args.vif1_code_commit or
                        args.combined_host or args.iop_ready_cache_reuse)
        if (args.source_execution_check or args.successor_links_only or args.with_successor_links or
                args.vu1_runner_only or args.candidate_runner):
            args.source_execution_check = True
        if args.event_budget_only or args.with_event_budget_reuse or args.source_execution_check:
            args.execution_check = True
        if args.vu1_runner_only and not args.candidate_runner:
            raise ValueError("VU1-only arm requires a distinct candidate runner")
        if bool(args.candidate_runner) != bool(args.vu1_control_receipt and args.vu1_candidate_receipt):
            raise ValueError("candidate runner requires both matched static receipts")
        if not args.candidate_runner and (args.vu1_control_receipt or args.vu1_candidate_receipt):
            raise ValueError("static receipt options require a candidate runner")
        if args.async_source_execution and (args.sync or not args.source_execution_check or
                not args.control or not args.recording or args.max_dispatches <= 27500000 or
                not (args.vu1_runner_only or args.experiment)):
            raise ValueError("async source replay requires a source candidate, external recording and late window")
        if args.execution_check and (not args.control or not (args.sync or args.async_source_execution) or
                not args.recording or (args.experiment is None and not (args.event_budget_only or
                    args.successor_links_only or args.vu1_runner_only)) or
                prior_dir is not None or args.source_comparison is not None or
                args.prior_source_comparison is not None or args.reference_sha256):
            raise ValueError("execution check requires --control, --sync or --async-source-execution, --recording and one candidate")
        if args.async_report_clock and (not args.report_clock_stride or args.sync):
            raise ValueError("--async-report-clock requires --report-clock-stride without --sync")
        if cadence_mode and (not args.control or
                (not args.async_report_clock and (not args.sync or not args.recording)) or
                args.async_raster or prior_dir is not None or
                args.source_comparison is not None or
                args.prior_source_comparison is not None or args.reference_sha256):
            raise ValueError("cadence comparison requires --control and --sync --recording or --async-report-clock")
        lean_mode = args.async_lean or args.sync_lean
        strict_raster = (args.raster_early_depth or args.raster_bilinear_coords or
                         args.raster_plot_address_cache or args.gpu_regular_timestamps_off or
                         args.raster_dense_workgroup or args.gs_packed_direct)
        raster_mode = args.raster_lazy_setup or args.raster_tile8 or strict_raster or lean_mode
        async_mode = args.async_raster or args.async_lean
        verify_inventory = async_mode or args.sync_lean or strict_raster
        if strict_raster and (not args.sync or not args.recording):
            raise ValueError("strict raster experiments require --sync and --recording")
        if args.sync_lean:
            if args.async_raster or not args.recording:
                raise ValueError("--sync-lean requires --recording and no asynchronous mode")
            args.sync = True
        if args.lean_component is not None and not args.async_lean:
            raise ValueError("--lean-component requires --async-lean")
        lean_component = args.lean_component or "all"
        if args.async_lean and (args.sync or args.async_raster or not args.recording):
            raise ValueError("--async-lean requires --recording and no other async/sync mode")
        if args.async_raster and (not args.raster_tile8 or args.sync or not args.recording):
            raise ValueError("--async-raster requires --raster-tile8 and --recording, without --sync")
        if raster_mode and (not args.control or not (args.sync or async_mode) or
                prior_dir is not None or args.source_comparison is not None or
                args.prior_source_comparison is not None or args.reference_sha256):
            raise ValueError("raster comparison requires --control and --sync or --async-raster; no other candidate")
        if prior_dir is not None and (not args.control or not args.sync):
            raise ValueError("prior experiment comparison requires --control --sync")
        if (args.output.exists() or args.output.with_suffix(".zip").exists() or
                any(args.output.is_relative_to(path) for path in
                    (args.profile, args.experiment, args.disc) if path is not None) or
                (prior_dir is not None and args.output.is_relative_to(prior_dir))):
            raise ValueError("use a fresh output directory outside the cache and disc")
        if not args.runner.is_file() or not args.elf.is_file() or not args.disc.is_dir():
            raise ValueError("runner, ELF or disc path missing")
        if not 1 <= args.max_dispatches <= 0xffffffff or args.timeout_seconds < 1:
            raise ValueError("invalid dispatch or timeout budget")
        if raster_mode or cadence_mode or args.event_budget_only or args.successor_links_only or args.vu1_runner_only:
            baseline, candidate, hashes = validate_raster_library(args.profile, args.elf)
            prior_library = None
        elif args.source_comparison is not None:
            if prior_dir is None or not args.reference_sha256:
                raise ValueError("source comparison requires a pinned accepted reference and --control --sync")
            baseline, candidate, hashes = validate_source_libraries(
                args.profile, args.experiment, args.elf, args.source_comparison)
            if args.prior_source_comparison is not None:
                original, prior_library, prior_hashes = validate_source_libraries(
                    args.profile, prior_dir, args.elf, args.prior_source_comparison)
                digest = prior_hashes["dedup"]
                if (original != baseline or prior_hashes["baseline"] != hashes["baseline"] or
                        digest != args.reference_sha256 or digest in hashes.values() or
                        prior_library.resolve() == candidate.resolve()):
                    raise ValueError("previous source O5 reference identity differs")
                hashes["prior"] = digest
            else:
                prior_library, hashes["prior"] = validate_source_reference(
                    prior_dir, args.profile, candidate, baseline, hashes, args.reference_sha256)
        else:
            if args.reference_sha256 or args.prior_source_comparison:
                raise ValueError("source reference options require --source-comparison")
            baseline, candidate, hashes = validate_libraries(args.profile, args.experiment, args.elf)
            prior_library = None
            if prior_dir is not None:
                prior_library, hashes["prior"] = validate_prior(
                    args.experiment, prior_dir, candidate, baseline, hashes)
        env = replay_environment(Path(__file__).resolve().parents[1])
        if args.sync:
            env.update(PS2_VU1_ASYNC="0", PS2_GS_ASYNC="0")
        elif async_mode or args.async_report_clock or args.async_source_execution:
            env.update(PS2_VU1_ASYNC="1", PS2_GS_ASYNC="1")
        if (args.async_report_clock or args.combined_host) and env["PS2_VU1_AOT"] != "static":
            raise ValueError("this comparison requires PS2_VU1_AOT=static (inventory embedded in runner)")
        if args.combined_host:
            env["PS2_VU1_REQUIRE_NATIVE"] = "1"
        if raster_mode:
            env.update(PS2_RASTER_LAZY_SETUP="0", PS2_RASTER_EARLY_DEPTH="0",
                       PS2_RASTER_BILINEAR_COORDS="0", PS2_RASTER_PLOT_ADDRESS_CACHE="0",
                       PS2_GPU_REGULAR_TIMESTAMPS="1", PS2_RASTER_DENSE_WORKGROUP="0",
                       PS2_GS_PACKED_DIRECT="0",
                       PS2_RUNTIME_PROFILE="0",
                       PS2_PROFILE_PCS="0")
            env.pop("PS2_GPU_PROFILE", None)
        if args.raster_tile8 or strict_raster or lean_mode:
            env.update(PS2_RASTER_TILE="16", PS2_RASTER_WORKGROUP="16")
        if strict_raster:
            env.update(lean_overrides("hotspots"))
            env.update(lean_overrides("boundary"))
            # No deferred worker exists in synchronous runs. Its report
            # retains the default true flag, but collects no overlap data.
            env["PS2_VU1_NATIVE_OVERLAP_PROFILE"] = "1"
        if lean_mode:
            env.update(PS2_REPORT_HOTSPOTS="1", PS2_REPORT_BOUNDARY_TIMING="1",
                       PS2_VU1_NATIVE_OVERLAP_PROFILE="1")
        if cadence_mode:
            env.update(PS2_TRACE_STRIDE_MASK="0", PS2_REPORT_CLOCK_STRIDE="1",
                       PS2_SKIP_DISABLED_PROFILE_SCOPES="0", PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT="0",
                       PS2_RUNTIME_PROFILE="0",
                       PS2_PROFILE_EE_PHASES="0", PS2_PROFILE_PCS="0",
                       PS2_PROFILE_HORIZON="0", PS2_REPORT_HOTSPOTS="0",
                       PS2_REPORT_BOUNDARY_TIMING="0", PS2_VU1_WORKER_PROFILE="0",
                       PS2_VU1_NATIVE_OVERLAP_PROFILE="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0")
        if args.iop_ready_cache_reuse:
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_FAST_QUIET_TURNS="0",
                       PS2_IOP_COALESCE_IDLE_TURNS="0", PS2_REPORT_CLOCK_STRIDE="256",
                       PS2_SKIP_DISABLED_PROFILE_SCOPES="1")
        if args.execution_check:
            if env["PS2_VU1_AOT"] != "static":
                raise ValueError("execution check requires static VU1 AOT")
            env.update(PS2_EE_REUSE_EVENT_BUDGET="0", PS2_VU1_REQUIRE_NATIVE="1")
        if args.source_execution_check:
            env["PS2_EE_SUCCESSOR_LINKS"] = "0"
        if args.async_source_execution:
            env["PS2_P5Q_PRESENT_PROGRESS"] = "1"
        candidate_env = dict(env)
        if args.successor_links_only or args.with_successor_links:
            candidate_env["PS2_EE_SUCCESSOR_LINKS"] = "1"
        if args.event_budget_only or args.with_event_budget_reuse:
            candidate_env["PS2_EE_REUSE_EVENT_BUDGET"] = "1"
        if args.iop_ready_cache_reuse:
            candidate_env["PS2_IOP_REUSE_READY_CACHE"] = "1"
        if args.trace_stride_mask:
            candidate_env["PS2_TRACE_STRIDE_MASK"] = "1"
        if args.report_clock_stride or args.combined_host:
            candidate_env["PS2_REPORT_CLOCK_STRIDE"] = "256"
        if args.skip_disabled_profile_scopes or args.combined_host:
            candidate_env["PS2_SKIP_DISABLED_PROFILE_SCOPES"] = "1"
        if args.vif1_code_commit:
            candidate_env["PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT"] = "1"
        if args.raster_lazy_setup:
            candidate_env["PS2_RASTER_LAZY_SETUP"] = "1"
        elif args.raster_tile8:
            candidate_env.update(PS2_RASTER_TILE="8", PS2_RASTER_WORKGROUP="8")
        elif args.raster_early_depth:
            candidate_env["PS2_RASTER_EARLY_DEPTH"] = "1"
        elif args.raster_bilinear_coords:
            candidate_env["PS2_RASTER_BILINEAR_COORDS"] = "1"
        elif args.raster_plot_address_cache:
            candidate_env["PS2_RASTER_PLOT_ADDRESS_CACHE"] = "1"
        elif args.gpu_regular_timestamps_off:
            candidate_env["PS2_GPU_REGULAR_TIMESTAMPS"] = "0"
        elif args.raster_dense_workgroup:
            candidate_env["PS2_RASTER_DENSE_WORKGROUP"] = "1"
        elif args.gs_packed_direct:
            candidate_env["PS2_GS_PACKED_DIRECT"] = "1"
        elif args.async_lean:
            candidate_env.update(lean_overrides(lean_component))
        elif args.sync_lean:
            # The overlap collector is already inactive with no worker.
            # Leave its configured flag alone for exact report equality.
            candidate_env.update(lean_overrides("hotspots"))
            candidate_env.update(lean_overrides("boundary"))
        inputs = {"runner_sha256": sha(args.runner), "elf_sha256": sha(args.elf),
                  "library_sha256": hashes}
        if args.candidate_runner:
            from vu1_register_pilot import validate_pair
            if args.runner.resolve() == args.candidate_runner.resolve() or sha(args.candidate_runner) == inputs["runner_sha256"]:
                raise ValueError("VU1 runner identity must differ")
            inputs["candidate_runner_sha256"] = sha(args.candidate_runner)
            inputs["vu1_static"] = validate_pair(args.vu1_control_receipt, args.vu1_candidate_receipt)
        if args.source_comparison is not None:
            inputs["source_comparison_sha256"] = sha(args.source_comparison)
        if args.prior_source_comparison is not None:
            inputs["prior_source_comparison_sha256"] = sha(args.prior_source_comparison)
        if verify_inventory:
            from replay_ee_graphics_sweep import aot_identity
            vu1_directory = Path(env["PS2_VU1_AOT"]).resolve()
            inputs["vu1_inventory"] = aot_identity(vu1_directory)
        if args.recording:
            inputs["recording_sha256"] = sha(args.recording)
            external_polls = record_count(args.recording)
        card = env.get("PS2_MEMCARD")
        if card:
            inputs["memcard_sha256"] = sha(Path(card))
        receipt = {"inputs": inputs, "environment": {
            k: v for k, v in sorted(env.items()) if k.startswith(("SDBZ_", "EE_WEBGPU_")) or k in ("PS2_SCALE", "PS2_RASTER_TILE", "PS2_RASTER_WORKGROUP", "PS2_RASTER_LAZY_SETUP", "PS2_RASTER_EARLY_DEPTH", "PS2_RASTER_BILINEAR_COORDS", "PS2_RASTER_PLOT_ADDRESS_CACHE", "PS2_GPU_REGULAR_TIMESTAMPS", "PS2_RASTER_DENSE_WORKGROUP", "PS2_GS_PACKED_DIRECT")},
            "baseline": None, "control": None, "dedup": None, "pad_replay": None,
            "control_pad_replay": None, "control_trace": None, "dedup_trace": None,
            "error": None, "libraries_unchanged": False}
        if raster_mode:
            receipt["experiment_mode"] = ("sync_lean" if args.sync_lean else
                                          "async_lean" if args.async_lean else
                                          "raster_tile8" if args.raster_tile8 else
                                          "raster_early_depth" if args.raster_early_depth else
                                          "raster_bilinear_coords" if args.raster_bilinear_coords else
                                          "raster_plot_address_cache" if args.raster_plot_address_cache else
                                          "gpu_regular_timestamps_off" if args.gpu_regular_timestamps_off else
                                          "raster_dense_workgroup" if args.raster_dense_workgroup else
                                          "gs_packed_direct" if args.gs_packed_direct else "raster_lazy_setup")
            receipt["async_raster"] = args.async_raster
            if lean_mode:
                receipt["lean_component"] = "ee-report" if args.sync_lean else lean_component
            receipt["candidate_environment_overrides"] = {
                key: value for key, value in candidate_env.items() if env.get(key) != value}
        if cadence_mode:
            receipt["experiment_mode"] = ("iop_ready_cache_reuse" if args.iop_ready_cache_reuse
                                          else "combined_host" if args.combined_host
                                          else "report_clock_stride" if args.report_clock_stride
                                          else "vif1_code_commit" if args.vif1_code_commit
                                          else "skip_disabled_profile_scopes" if args.skip_disabled_profile_scopes
                                          else "trace_stride_mask")
            receipt["asynchronous"] = args.async_report_clock
            receipt["environment"].update({
                key: env[key] for key in ("PS2_VU1_AOT", "PS2_VU1_ASYNC", "PS2_GS_ASYNC",
                                         "PS2_REPORT_CLOCK_STRIDE", "PS2_REPORT_SNAPSHOT_MS",
                                         "PS2_SKIP_DISABLED_PROFILE_SCOPES", "PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT",
                                         "PS2_TRACE_STRIDE_MASK", "PS2_DISPATCH_TRACE_EVERY",
                                         "PS2_RUNTIME_PROFILE", "PS2_PROFILE_EE_PHASES",
                                         "PS2_REPORT_HOTSPOTS", "PS2_REPORT_BOUNDARY_TIMING",
                                         "PS2_PROFILE_PCS", "PS2_PROFILE_HORIZON",
                                         "PS2_VU1_WORKER_PROFILE", "PS2_VU1_NATIVE_OVERLAP_PROFILE",
                                         "PS2_PROFILE_IOP_SERVICE", "PS2_PROFILE_IOP_KERNEL")})
            receipt["candidate_environment_overrides"] = {
                key: value for key, value in candidate_env.items() if env.get(key) != value}
            if args.combined_host:
                receipt["environment"]["PS2_VU1_REQUIRE_NATIVE"] = env["PS2_VU1_REQUIRE_NATIVE"]
            if args.iop_ready_cache_reuse:
                receipt["environment"].update({key: env[key] for key in (
                    "PS2_IOP_REUSE_READY_CACHE", "PS2_IOP_FAST_QUIET_TURNS",
                    "PS2_IOP_COALESCE_IDLE_TURNS")})
        if args.execution_check:
            receipt["execution_check"] = True
            receipt["asynchronous_source_execution"] = args.async_source_execution
            receipt["environment"].update({key: value for key, value in sorted(env.items())
                                           if key.startswith("PS2_")})
            receipt["candidate_environment_overrides"] = {
                key: value for key, value in candidate_env.items() if env.get(key) != value}
        if args.recording:
            receipt["external_recording"] = str(args.recording)
        if prior_library is not None:
            receipt.update(prior=None, prior_pad_replay=None, prior_trace=None)
        args.output.mkdir(parents=True)
        try:
            if args.recording:
                recording = args.recording
                receipt["recorded_polls"] = external_polls
                print("Baseline: replaying the existing PAD0 recording.", flush=True)
                receipt["baseline"] = run_one(args, baseline, args.output / "baseline",
                                              dict(env, PS2_PAD0_REPLAY=str(recording)))
                summary = replay_summary(args.output / "baseline" / "stderr.log")
                receipt["baseline_pad_replay"] = summary
                if (not summary or not summary["valid"] or
                        summary["consumed"] != external_polls or summary["total"] != external_polls):
                    raise ValueError("baseline did not consume the existing recording")
            else:
                print("Baseline: play to the dispatch limit; PAD0 input is recorded.", flush=True)
                receipt["baseline"] = run_one(args, baseline, args.output / "baseline",
                                              dict(env, PS2_PAD0_RECORD="1"))
                recording = args.output / "baseline" / "stderr.log"
                receipt["recorded_polls"] = record_count(recording)
            if receipt["baseline"]["returncode"] != 4 or not terminal_budget(args.output / "baseline", args.max_dispatches):
                raise ValueError("baseline failed to produce a terminal report")
            if args.control:
                print("Control: replaying the recording on the original DLL.", flush=True)
                receipt["control"] = run_one(args, baseline, args.output / "control",
                                             dict(env, PS2_PAD0_REPLAY=str(recording)))
                receipt["control_pad_replay"] = replay_summary(args.output / "control" / "stderr.log")
                receipt["control_trace"] = trace_comparison(
                    args.output / "baseline" / "stdout.log", args.output / "control" / "stdout.log")
                receipt["control"]["terminal_budget_reached"] = terminal_budget(
                    args.output / "control", args.max_dispatches)
                # Continue even on a failed A/A control: collect comparable
                # evidence, but never declare a matched A/B result.
            if prior_library is not None:
                print("Prior experiment: replaying the recorded PAD0 polls.", flush=True)
                receipt["prior"] = run_one(args, prior_library, args.output / "prior",
                                           dict(env, PS2_PAD0_REPLAY=str(recording)))
                receipt["prior_pad_replay"] = replay_summary(args.output / "prior" / "stderr.log")
                receipt["prior_trace"] = trace_comparison(
                    args.output / "baseline" / "stdout.log", args.output / "prior" / "stdout.log")
                receipt["prior"]["terminal_budget_reached"] = terminal_budget(
                    args.output / "prior", args.max_dispatches)
            print("Candidate: replaying the recorded PAD0 polls.", flush=True)
            candidate_args = argparse.Namespace(**vars(args))
            if args.candidate_runner:
                candidate_args.runner = args.candidate_runner
            receipt["dedup"] = run_one(candidate_args, candidate, args.output / "dedup",
                                       dict(candidate_env, PS2_PAD0_REPLAY=str(recording)))
            receipt["pad_replay"] = replay_summary(args.output / "dedup" / "stderr.log")
            receipt["dedup_trace"] = trace_comparison(
                args.output / "baseline" / "stdout.log", args.output / "dedup" / "stdout.log")
            receipt["dedup"]["terminal_budget_reached"] = terminal_budget(
                args.output / "dedup", args.max_dispatches)
            if verify_inventory and all(terminal_budget(args.output / arm, args.max_dispatches)
                                        for arm in ("baseline", "control", "dedup")):
                # Save workload evidence even if A/A trace matching fails.
                # It is deliberately not a substitute for the strict gate.
                workload_key = "sync_workload" if args.sync else "async_workload"
                receipt[workload_key] = async_workload_evidence(args.output)
                if lean_mode or strict_raster:
                    for arm, info in receipt[workload_key]["arms"].items():
                        expected_env = candidate_env if arm == "dedup" else env
                        expected = {name: expected_env[key] == "1"
                                    for name, key in LEAN_DIAGNOSTICS.items()}
                        if strict_raster:
                            worker = read_json(args.output / arm / "report.json")["vu1_worker"]
                            if (worker["enabled"] is not False or worker["pending"] is not False or
                                    worker["submitted_jobs"] != 0 or worker["ee_native_overlap_intervals"] != 0):
                                raise ValueError("synchronous VU1 worker unexpectedly active: " + arm)
                        observed = report_options(args.output / arm / "stdout.log")
                        observed["overlap"] = info["overlap_enabled"]
                        info["diagnostic_options"] = observed
                        if observed != expected or info["hotspots_enabled"] is not expected["hotspots"]:
                            raise ValueError("host diagnostic settings not confirmed: " + arm)
            if (args.async_report_clock or args.async_source_execution) and all(
                    terminal_budget(args.output / arm, args.max_dispatches)
                    for arm in ("baseline", "control", "dedup")):
                receipt["async_workload"] = async_workload_evidence(args.output)
            if args.async_source_execution:
                receipt["late_execution"] = {arm: late_execution_window(
                    args.output / arm / "stderr.log", args.max_dispatches, require_presents=True)
                    for arm in ("baseline", "control", "dedup")}
            if args.control:
                control = receipt["control_pad_replay"]
                if (not control or not control["valid"] or
                        control["consumed"] != receipt["recorded_polls"] or
                        control["total"] != receipt["recorded_polls"] or
                        receipt["control"]["returncode"] != 4 or
                        not receipt["control"]["terminal_budget_reached"] or
                        not receipt["control_trace"]["common_samples"] or
                        receipt["control_trace"]["different_common_samples"] or
                        receipt["control_trace"]["unpaired_samples"]):
                    raise ValueError("A/A control not matched; dedup result remains diagnostic")
            if prior_library is not None:
                parent = receipt["prior_pad_replay"]
                trace = receipt["prior_trace"]
                if (not parent or not parent["valid"] or
                        parent["consumed"] != receipt["recorded_polls"] or
                        parent["total"] != receipt["recorded_polls"] or
                        receipt["prior"]["returncode"] != 4 or
                        not receipt["prior"]["terminal_budget_reached"] or
                        not trace["common_samples"] or trace["different_common_samples"] or
                        trace["unpaired_samples"]):
                    raise ValueError("prior experiment replay not matched")
            replay = receipt["pad_replay"]
            if (not replay or not replay["valid"] or replay["consumed"] != receipt["recorded_polls"]
                    or replay["total"] != receipt["recorded_polls"]):
                raise ValueError("PAD0 replay diverged or ended early; not a matched comparison")
            if receipt["dedup"]["returncode"] != 4 or not receipt["dedup"]["terminal_budget_reached"]:
                raise ValueError("deduplicated replay failed to produce a terminal budget report")
            if (not receipt["dedup_trace"]["common_samples"] or
                    receipt["dedup_trace"]["different_common_samples"] or
                    receipt["dedup_trace"]["unpaired_samples"]):
                raise ValueError("sampled dispatch transitions differ; not a matched comparison")
            if args.execution_check:
                expected = b"1" if args.event_budget_only or args.with_event_budget_reuse else b"0"
                receipt["execution_outputs"] = validate_cadence_outputs(
                    args.output, b"EE event budget offset reuse: ", b"0", expected,
                    asynchronous=args.async_source_execution)
                report_hashes = set()
                for arm in ("baseline", "control", "dedup"):
                    folder = args.output / arm
                    report = read_json(folder / "report.json")
                    report_hashes.add(execution_report_digest(report, True) if args.async_source_execution
                                      else sha(folder / "report.json"))
                    aot = report["vu1_aot"]
                    if (not aot["programs"] or not aot["native_pairs"] or
                            aot["interpreter_fallbacks"] or
                            report["vu1_worker"]["enabled"] is not args.async_source_execution or
                            report["timing_observer_failed"] or report["m2_iop_guest_fault"]):
                        raise ValueError("execution native/timing gate failed: " + arm)
                if len(report_hashes) != 1:
                    raise ValueError("execution terminal reports differ after permitted host timing normalization" if
                                     args.async_source_execution else "execution terminal reports are not byte-identical")
                receipt["execution_outputs"]["report_sha256"] = report_hashes.pop()
                if args.source_execution_check:
                    linked = args.successor_links_only or args.with_successor_links
                    receipt["successor_outputs"] = validate_cadence_outputs(
                        args.output, b"EE successor links: ", b"0", b"1" if linked else b"0",
                        asynchronous=args.async_source_execution)
                    if linked:
                        from vu1_register_pilot import successor_link_hits
                        receipt["successor_link_hits"] = successor_link_hits(
                            (args.output / "dedup" / "stdout.log").read_bytes())
            if args.combined_host:
                receipt["combined_host_outputs"] = validate_combined_host_outputs(args.output)
                for arm in ("baseline", "control", "dedup"):
                    report = read_json(args.output / arm / "report.json")
                    aot = report["vu1_aot"]
                    if (not aot["programs"] or not aot["native_pairs"] or
                            aot["interpreter_fallbacks"] or report["vu1_worker"]["enabled"] or
                            report["timing_observer_failed"] or report["m2_iop_guest_fault"]):
                        raise ValueError("combined host native execution or timing gate failed: " + arm)
            if args.iop_ready_cache_reuse:
                receipt["iop_ready_cache_outputs"] = validate_cadence_outputs(
                    args.output, b"IOP reuse ready cache: ", b"0", b"1")
                cache_counts = {}
                for arm in ("baseline", "control", "dedup"):
                    matches = re.findall(
                        rb"(?m)^IOP ready cache totals: rebuilds=(\d+) syscall_reuses=(\d+)\r?$",
                        (args.output / arm / "stdout.log").read_bytes())
                    if len(matches) != 1:
                        raise ValueError("missing IOP ready-cache totals: " + arm)
                    rebuilds, reuses = map(int, matches[0])
                    cache_counts[arm] = {"rebuilds": rebuilds, "syscall_reuses": reuses}
                receipt["iop_ready_cache_counts"] = cache_counts
                if (cache_counts["baseline"] != cache_counts["control"] or
                        cache_counts["baseline"]["syscall_reuses"] != 0 or
                        cache_counts["dedup"]["syscall_reuses"] == 0 or
                        cache_counts["dedup"]["rebuilds"] >= cache_counts["baseline"]["rebuilds"]):
                    raise ValueError("IOP ready-cache reuse was not exercised or did not reduce rebuilds")
            if args.trace_stride_mask:
                receipt["trace_stride_outputs"] = validate_trace_stride_outputs(args.output)
            if args.skip_disabled_profile_scopes:
                receipt["disabled_scope_outputs"] = validate_disabled_scope_outputs(args.output)
            if args.vif1_code_commit:
                receipt["vif1_code_commit_outputs"] = validate_vif1_code_commit_outputs(args.output)
            if args.report_clock_stride:
                receipt["report_clock_outputs"] = validate_report_clock_outputs(
                    args.output, asynchronous=args.async_report_clock)
            if raster_mode:
                receipt["raster_outputs"] = validate_raster_outputs(
                    args.output, tile8=args.raster_tile8, async_raster=async_mode,
                    lean=lean_mode, early_depth=args.raster_early_depth,
                    bilinear_coords=args.raster_bilinear_coords,
                    plot_address_cache=args.raster_plot_address_cache,
                    gpu_regular_timestamps_off=args.gpu_regular_timestamps_off,
                    raster_dense_workgroup=args.raster_dense_workgroup,
                    gs_packed_direct=args.gs_packed_direct)
        except (OSError, ValueError, KeyError) as error:
            receipt["error"] = str(error)
        finally:
            receipt["runner_unchanged"] = sha(args.runner) == inputs["runner_sha256"]
            if args.candidate_runner:
                try:
                    receipt["candidate_runner_unchanged"] = (sha(args.candidate_runner) == inputs["candidate_runner_sha256"] and
                        validate_pair(args.vu1_control_receipt, args.vu1_candidate_receipt) == inputs["vu1_static"])
                except (OSError, ValueError, KeyError):
                    receipt["candidate_runner_unchanged"] = False
            if verify_inventory:
                try:
                    receipt["vu1_inventory_unchanged"] = (
                        aot_identity(vu1_directory) == inputs["vu1_inventory"])
                except (OSError, ValueError):
                    receipt["vu1_inventory_unchanged"] = False
            if args.recording:
                receipt["recording_unchanged"] = sha(args.recording) == inputs["recording_sha256"]
            receipt["libraries_unchanged"] = (
                sha(baseline) == hashes["baseline"] and sha(candidate) == hashes["dedup"] and
                (prior_library is None or sha(prior_library) == hashes["prior"]))
            if args.source_comparison is not None:
                receipt["source_comparison_unchanged"] = (
                    sha(args.source_comparison) == inputs["source_comparison_sha256"])
            if args.prior_source_comparison is not None:
                receipt["prior_source_comparison_unchanged"] = (
                    sha(args.prior_source_comparison) == inputs["prior_source_comparison_sha256"])
            if card:
                receipt["memcard_unchanged"] = sha(Path(card)) == inputs["memcard_sha256"]
            (args.output / "comparison.json").write_text(
                json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
            archive = shutil.make_archive(str(args.output), "zip", args.output)
            print("Comparison archive:", archive, flush=True)
        if (receipt["error"] or not receipt["libraries_unchanged"] or not receipt["runner_unchanged"] or
                not receipt.get("candidate_runner_unchanged", True) or
                not receipt.get("memcard_unchanged", True) or
                not receipt.get("recording_unchanged", True) or
                not receipt.get("vu1_inventory_unchanged", True) or
                not receipt.get("source_comparison_unchanged", True) or
                not receipt.get("prior_source_comparison_unchanged", True)):
            print("Replay requires investigation:", receipt["error"], file=sys.stderr)
            return 1
        return 0
    except (OSError, ValueError, KeyError) as error:
        print(f"EE dedup replay refused: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
