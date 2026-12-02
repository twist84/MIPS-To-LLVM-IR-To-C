#!/usr/bin/env python3
"""Gameplay-oriented A/A/B comparison; scheduler traces are evidence, not admission gates."""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import shutil
import subprocess
import sys
import zipfile

from replay_ee_dedup_experiment import (
    read_json, replay_environment, run_one, sha, terminal_budget, validate_raster_library,
    late_execution_window,
)
from vu1_register_pilot import host_configuration, receipt, save_runner
from packed_profile_compare import P6_TARGETS, P8_EXTRA_TARGETS, compare_packed_profiles
from ee_boundary_attribution import horizon_evidence, overlap_evidence
from ee_host_core_evidence import host_core_evidence
from ee_fastmem_evidence import (fastmem_environment, fastmem_evidence, static_fastmem_inventory,
                                quad_confirmation_order, fastmem_comparability)


def recording_script(raw):
    """Convert a reset-free digital PAD fixture to poll-index holds; reject analog input."""
    samples = []
    footer = None
    for line in raw.splitlines():
        if line.startswith("PAD0 input: "):
            if footer is not None:
                raise ValueError("PAD recording contains samples after footer")
            parts = line[len("PAD0 input: "):].split()
            if len(parts) != 10 or any(not p.isdecimal() for p in parts):
                raise ValueError("malformed PAD sample")
            seq, poll, mode, tx, rx, buttons, *axes = map(int, parts)
            if (seq != len(samples) + 1 or poll != seq or not 0 <= mode <= 511 or
                    not 1 <= tx <= 511 or not 1 <= rx <= 511 or not 0 <= buttons <= 65535 or
                    axes != [128] * 4):
                raise ValueError("PAD fixture must be sequential, reset-free and digital-only")
            samples.append(buttons)
        elif line.startswith("PAD0 input summary: record "):
            count = line[len("PAD0 input summary: record "):]
            if footer is not None or not count.isdecimal():
                raise ValueError("invalid PAD recording footer")
            footer = int(count)
    if not samples or footer != len(samples):
        raise ValueError("incomplete PAD recording")
    names = ("select", "l3", "r3", "start", "up", "right", "down", "left",
             "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square")
    steps = []
    start = 0
    while start < len(samples):
        mask = samples[start]
        end = start + 1
        while end < len(samples) and samples[end] == mask and end - start < 600:
            end += 1
        if mask:
            buttons = "+".join(name for bit, name in enumerate(names) if mask & (1 << bit))
            steps.append(f"{start + 1}:{end - start}:{buttons}")
        start = end
    if not steps or len(steps) > 256:
        raise ValueError("PAD recording has no digital holds or exceeds script capacity")
    return ",".join(steps)


def scripted_polls(raw, expected_polls):
    matches = re.findall(rb"(?m)^IOP SIO2 pad0 script: polls=(\d+) scripted_polls=(\d+) steps=(\d+)\r?$", raw)
    if len(matches) != 1:
        raise ValueError("missing controller script summary")
    polls, pressed, steps = map(int, matches[0])
    if polls != expected_polls or not 0 < pressed <= polls or not steps:
        raise ValueError("controller script not exercised")
    return {"pad_polls": polls, "scripted_polls": pressed, "script_steps": steps}


def packed_target_work(report, targets):
    rows = {}
    for row in report["vu1_aot"]["program_profiles"]:
        identity = (row["pc"], row["code_fnv1a64"])
        if identity in targets:
            if identity in rows or row["native_pairs"] <= 0 or row["native_runs"] <= 0:
                raise ValueError("duplicate or unexercised packed correction target")
            rows[identity] = {"pc": identity[0], "code_fnv1a64": identity[1],
                              "native_pairs": row["native_pairs"], "native_runs": row["native_runs"]}
    if set(rows) != targets:
        raise ValueError("missing authenticated packed correction target")
    return [rows[identity] for identity in sorted(rows)]


def iop_service_evidence(raw, limit, quiet, clock):
    totals = re.findall(
        rb"(?m)^IOP scheduler totals: dispatches=(\d+) logical_turns=(\d+) "
        rb"service_batches=(\d+) kernel_runs=(\d+) quiet_advances=(\d+) debt=(\d+)\r?$", raw)
    fast = re.findall(
        rb"(?m)^IOP SPU2 clock fast path: enabled=(\d+) advances=(\d+)\r?$", raw)
    quiet_rows = re.findall(
        rb"(?m)^IOP clock quiet: enabled=1 attempts=(\d+) advanced=(\d+) "
        rb"fallback=(\d+) cycles=(\d+)\r?$", raw)
    if len(totals) != 1 or len(fast) != 1 or len(quiet_rows) != int(quiet):
        raise ValueError("missing IOP service policy or accounting")
    dispatched, turns, batches, runs, advances, debt = map(int, totals[0])
    enabled, clock_advances = map(int, fast[0])
    if (dispatched != limit or turns != batches or runs + advances != batches or
            not batches or enabled != int(clock) or (not clock and clock_advances) or
            (not quiet and advances)):
        raise ValueError("unexpected IOP service accounting or policy")
    attempts, advanced, fallback, cycles = map(int, quiet_rows[0]) if quiet else (0, 0, 0, 0)
    if (advanced != advances or attempts != advanced + fallback or attempts > batches or
            cycles < advanced or cycles > 256 * advanced):
        raise ValueError("inconsistent quiet cycle accounting")
    return {"logical_turns": turns, "service_batches": batches, "kernel_runs": runs,
            "quiet_attempts": attempts, "quiet_advances": advanced, "quiet_cycles": cycles,
            "spu2_clock_fast_advances": clock_advances, "debt": debt}


def gameplay_window(raw, first, last):
    rows = [(int(d), float(ms), int(f)) for d, ms, f in re.findall(
        rb"(?m)^EE progress: dispatched=(\d+) pc=0x[0-9a-fA-F]+ "
        rb"elapsed_ms=([0-9.]+) [^\r\n]* fields=(\d+)\r?$", raw)]
    presents = [(int(d), int(n)) for d, n in re.findall(
        rb"(?m)^EE progress presents: dispatched=(\d+) presents=(\d+)\r?$", raw)]
    if not 0 < first < last or len(rows) < 2:
        raise ValueError("missing gameplay field progress")
    if [d for d, _, _ in rows] != [d for d, _ in presents]:
        raise ValueError("missing corresponding present progress")
    if any(b[0] <= a[0] or b[1] < a[1] or b[2] < a[2]
           for a, b in zip(rows, rows[1:])) or any(b[1] < a[1] for a, b in zip(presents, presents[1:])):
        raise ValueError("nonmonotonic gameplay progress")
    start = next((i for i, row in enumerate(rows) if row[2] >= first), None)
    end = next((i for i, row in enumerate(rows) if row[2] >= last), None)
    if start is None or end is None or start >= end:
        raise ValueError("requested late gameplay field window not reached")
    a, b = rows[start], rows[end]
    if a[2] - first > 8 or b[2] - last > 8:
        raise ValueError("field window sampled too coarsely")
    seconds = (b[1] - a[1]) / 1000
    fields = b[2] - a[2]
    count = presents[end][1] - presents[start][1]
    if seconds <= 0 or fields <= 0 or count <= 0:
        raise ValueError("no positive gameplay/presentation progress")
    return {"start_field": a[2], "end_field": b[2], "seconds": seconds,
            "guest_fields": fields, "presents": count,
            "guest_fields_per_second": fields / seconds, "presents_per_second": count / seconds,
            "dispatches_per_second": (b[0] - a[0]) / seconds}


def validate_gameplay(folder, run, limit, first, last, field_join, poll_stride, prepare_unpack, reuse_code, suffix_profile, batch_vu1, batch_probe, batch_limit, *, deterministic_join=0, observation_join=0):
    if run["returncode"] != 4 or not terminal_budget(folder, limit):
        raise ValueError("runner failed or did not reach requested dispatch budget")
    report = read_json(folder / "report.json")
    worker, aot, vif = report["vu1_worker"], report["vu1_aot"], report["m2_vif1_producer"]
    if (worker["enabled"] is not True or not worker["collected_jobs"] or worker["host_failures"] or
            worker["rejected_jobs"] or not aot["native_pairs"] or aot["interpreter_fallbacks"] or
            vif["vu_start_rejections"] or report["timing_observer_failed"] or report["m2_iop_guest_fault"]):
        raise ValueError("native execution, device or worker failure")
    stdout = (folder / "stdout.log").read_bytes().splitlines()
    if f"VU1 join at field: {field_join}".encode() not in stdout:
        raise ValueError("requested field policy not selected")
    if f"VU1 background poll stride: {poll_stride}".encode() not in stdout:
        raise ValueError("requested VU1 background poll cadence not selected")
    if f"VIF1 batch VU1 limit: {batch_limit}".encode() not in stdout:
        raise ValueError("requested VU1 batch limit not selected")
    if f"VIF1 batch VU1 probe: {batch_probe}".encode() not in stdout:
        raise ValueError("requested VU1 batch probe policy not selected")
    if f"VIF1 batch VU1 launches: {batch_vu1}".encode() not in stdout:
        raise ValueError("requested VU1 batching policy not selected")
    if f"VIF1 reuse staged code: {reuse_code}".encode() not in stdout:
        raise ValueError("requested VIF1 code reuse policy not selected")
    if f"VIF1 prepare narrow UNPACK: {prepare_unpack}".encode() not in stdout:
        raise ValueError("requested VIF1 preparation policy not selected")
    if (f"VU1 deterministic first-service join: {deterministic_join}".encode() not in stdout or
            f"VU1 deterministic observation join: {observation_join}".encode() not in stdout):
        raise ValueError("requested deterministic diagnostic policy differs")
    raw = (folder / "stderr.log").read_bytes()
    if b"GS async worker failed" in raw:
        raise ValueError("GS worker failure")
    if not report["m2_gs_presentation"]["window_present_succeeded"]:
        raise ValueError("no successful window presentation")
    pad = scripted_polls(raw, report["m2_iop_sio2"]["pad0_polls"])
    prepared = re.findall(rb"(?m)^VIF1 prepared narrow UNPACK: commands=(\d+) vectors=(\d+)\r?$", raw)
    if len(prepared) != 1:
        raise ValueError("missing prepared UNPACK summary")
    commands, vectors = map(int, prepared[0])
    if (not prepare_unpack and (commands or vectors)) or vectors < commands or vectors > 256 * commands:
        raise ValueError("invalid prepared UNPACK accounting")
    copies = re.findall(rb"(?m)^VIF1 staged code: copies=(\d+) reuses=(\d+)\r?$", raw)
    if len(copies) != 1:
        raise ValueError("missing staged code accounting")
    code_copies, code_reuses = map(int, copies[0])
    if not reuse_code and (code_copies or code_reuses):
        raise ValueError("unexpected private code reuse accounting")
    batches = re.findall(rb"(?m)^VIF1 batched VU1: jobs=(\d+) extra_launches=(\d+)\r?$", raw)
    if len(batches) != 1:
        raise ValueError("missing VU1 batching accounting")
    batched_jobs, extra_launches = map(int, batches[0])
    if ((not batch_vu1 and (batched_jobs or extra_launches)) or
            not 0 <= batched_jobs <= worker["collected_jobs"] or
            not batched_jobs <= extra_launches <= (batch_limit - 1) * batched_jobs):
        raise ValueError("invalid VU1 batch accounting")
    probe = None
    if batch_probe:
        rows = re.findall(rb"(?m)^VIF1 batch probe: launches=(\d+) path2_prefix=(\d+) original_eligible=(\d+) relaxed_eligible=(\d+) relaxed_extra=(\d+)\r?$", raw)
        if len(rows) != 1:
            raise ValueError("missing VU1 batch probe accounting")
        launches, path2, original, relaxed, extra = map(int, rows[0])
        stops = re.findall(rb"(?m)^VIF1 batch probe stop: reason=(\d+) count=(\d+)\r?$", raw)
        reasons = {int(reason): int(count) for reason, count in stops}
        if (launches != worker["submitted_jobs"] or len(reasons) != len(stops) or
                sum(reasons.values()) != launches or not 0 <= path2 <= launches or
                not 0 <= original <= relaxed <= launches or relaxed - original > path2 or
                not relaxed <= extra <= (batch_limit - 1) * relaxed or
                any(not 0 <= reason <= 137 or count <= 0 for reason, count in reasons.items())):
            raise ValueError("invalid VU1 batch probe accounting")
        probe = {"launches": launches, "path2_prefix": path2,
                 "original_eligible": original, "relaxed_eligible": relaxed,
                 "relaxed_extra_overlapping": extra, "stop_reasons": reasons}
    suffix_rows = re.findall(rb"(?m)^VIF1 launch suffix: opcode=(\d+) count=(\d+)\r?$", raw)
    suffixes = {int(op): int(count) for op, count in suffix_rows}
    if suffix_profile and (len(suffixes) != len(suffix_rows) or
            sum(suffixes.values()) != worker["submitted_jobs"] or
            any(not 0 <= op <= 128 or count <= 0 for op, count in suffixes.items())):
        raise ValueError("invalid VIF1 launch suffix accounting")
    final_window = (late_execution_window(folder / "stderr.log", limit,
                      begin=limit - 5000000, require_presents=True) if limit > 5000000 else None)
    return {"window": gameplay_window(raw, first, last), "final_dispatch_window": final_window,
            "prepared_unpack_commands": commands, "prepared_unpack_vectors": vectors,
            "staged_code_copies": code_copies, "staged_code_reuses": code_reuses,
            "launch_suffix_opcodes": suffixes, "batched_jobs": batched_jobs,
            "extra_launches": extra_launches, "batch_probe": probe, **pad,
            "final_pc": report["final_pc"],
            "final_fields": report["gs_fields_started"], "worker": worker,
            "vif1_starts": vif["vu_program_starts"], "native_pairs": aot["native_pairs"],
            "image_sha256": sha(folder / "gs-webgpu.ppm"),
            "report_sha256": sha(folder / "report.json")}


def profile_attribution(folder, arm, limit):
    report = read_json(folder / "report.json")
    raw = (folder / "stderr.log").read_bytes()
    profile = report["runtime_profile"]
    if arm == "ee-profile":
        intervals = [json.loads(line.split(b": ", 1)[1])
                     for line in raw.splitlines() if line.startswith(b"EE profile interval: ")]
        if not profile["enabled"] or not intervals or not profile["subsystems"]:
            raise ValueError("missing EE-side profile evidence")
        late = [row for row in intervals if row["start_dispatch"] >= limit - 5000000
                and row["end_dispatch"] > row["start_dispatch"]]
        return {"runner_profile": profile, "interval_count": len(intervals),
                "complete_late_intervals": late}
    if arm != "vu1-profile" or profile["enabled"]:
        raise ValueError("unexpected attribution policy")
    matches = re.findall(rb"(?m)^\[vu1\] worker profile snapshot dispatch=(\d+) fields=(\d+) aot=(\{[^\r\n]*\})\r?$", raw)
    if len(matches) != 2:
        raise ValueError("missing worker profile checkpoints")
    points = [(int(dispatch), int(fields), json.loads(payload)) for dispatch, fields, payload in matches]
    for point, target in zip(points, (limit - 5000000, limit - 500000)):
        if not target <= point[0] <= target + 65536:
            raise ValueError("worker profile checkpoint outside expected window")
    before, after = ({row["library_index"]: row for row in point[2]["program_profiles"]}
                     for point in points)
    if set(before) != set(after):
        raise ValueError("worker profile inventory changed")
    rows = []
    for index, last in after.items():
        first = before[index]
        if (first["pc"], first["code_fnv1a64"]) != (last["pc"], last["code_fnv1a64"]):
            raise ValueError("worker profile identity changed")
        delta = {key: last[key] - first[key] for key in
                 ("profiled_attempts", "profiled_pairs", "compiled_exclusive_ns")}
        if any(value < 0 for value in delta.values()):
            raise ValueError("worker profile counters regressed")
        rows.append(dict(delta, library_index=index, pc=last["pc"],
                         code_fnv1a64=last["code_fnv1a64"]))
    if not sum(row["compiled_exclusive_ns"] for row in rows):
        raise ValueError("worker profiling was not exercised")
    return {"checkpoints": [{"dispatch": p[0], "fields": p[1]} for p in points],
            "program_deltas": sorted(rows, key=lambda row: row["compiled_exclusive_ns"], reverse=True)}


def capture_hot_ee_ir(a, folder, root):
    """Package current gameplay-ranked EE source without altering the cache."""
    from collect_ee_hot_ir import collect
    first = a.max_dispatches - 5000000 + 1
    last = a.max_dispatches - 500000
    marker = f"EE PC profile window: first={first} last={last} (native entry ordinal)"
    if marker.encode() not in (folder / "stdout.log").read_bytes().splitlines():
        raise ValueError("requested EE PC profile window was not selected")
    csv_path = folder / "report.json.pc-profile.csv"
    if not csv_path.is_file() or not csv_path.stat().st_size:
        raise ValueError("missing EE PC profile export")
    cache = a.profile / "translation-cache.json"
    ir = a.profile / "ir"
    if not (ir / "ee_functions.json").is_file():
        raise ValueError("missing active EE source metadata")
    provenance = {"git_head": subprocess.check_output(
        ["git", "-C", str(root), "rev-parse", "HEAD"], text=True).strip()}
    replay = a.out / "ee-hot-profile-input.zip"
    with zipfile.ZipFile(replay, "x", zipfile.ZIP_DEFLATED) as archive:
        archive.write(csv_path, "first-boot.json.pc-profile.csv")
        archive.write(cache, "translation-cache.json")
        archive.writestr("replay-provenance.json", json.dumps(provenance))
    result = collect(replay, ir, a.out / "ee-hot-ir.zip", 25)
    return {"profile_window": [first, last], "selection": result}


def authenticate_p10(a, hashes, env):
    """Authenticate a completed P10 capture before an isolated EE experiment."""
    with zipfile.ZipFile(a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo) as archive:
        capture = json.loads(archive.read("gameplay-throughput.json"))
        if (capture["schema"] != "ps2-gameplay-throughput-v1" or capture["error"] is not None
                or not capture["attribution_only"] or len(capture["runs"]) != 1):
            raise ValueError("completed P10 EE PC capture required")
        reference = capture["runs"][0]
        if (reference["arm"] != "ee-pc-profile" or reference["returncode"] != 4
                or reference.get("error") is not None):
            raise ValueError("invalid P10 reference execution")
        for key in ("elf", "ee_library", "static_receipt", "static_manifest", "memcard",
                    "translation_cache", "ee_metadata"):
            if capture["inputs"].get(key) != hashes[key]:
                raise ValueError("P10 input differs: " + key)
        if (capture["pad_script"] != a.pad_script or capture["reference_rtc"] != env["PS2_RTC_FIXED_UTC"]
                or capture["requested_fields"] != [a.first_field, a.last_field]
                or capture["ee_hot_ir"]["profile_window"] !=
                    [a.max_dispatches - 5000000 + 1, a.max_dispatches - 500000]):
            raise ValueError("P10 workload or profile window differs")
        import hashlib
        image = archive.read(reference["folder"] + "/gs-webgpu.ppm")
        if hashlib.sha256(image).hexdigest() != reference["image_sha256"]:
            raise ValueError("P10 reference image hash differs")
        selection = a.out / "p10-ee-hot-ir.zip"
        with selection.open("xb") as output:
            output.write(archive.read("ee-hot-ir.zip"))
    with zipfile.ZipFile(selection) as archive:
        captured = json.loads(archive.read("selection.json"))
        if captured != capture["ee_hot_ir"]["selection"]:
            raise ValueError("P10 selection receipt differs")
    return selection, reference


def prepare_ee_vu0_packed(a, hashes, env, library):
    selection, reference = authenticate_p10(a, hashes, env)
    target = a.out / "ee-vu0-packed"
    command = [sys.executable, str(Path(__file__).with_name("build_ee_fmac_inline_experiment.py")),
               str(selection), "--ir", str(a.profile / "ir"), "--profile", str(a.profile),
               "--out", str(target), "--mode", "vu0-packed", "--jobs", str(a.jobs)]
    with (a.out / "build-ee-vu0-packed.log").open("wb") as log:
        subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
    plan = read_json(target / "helper-plan.json")
    candidate = target / library.name
    if (plan["mode"] != "experimental_vu0_packed" or plan["eligible_modules"] != 5
            or not 1 <= plan["replaced_modules"] <= 5
            or plan["baseline_library_sha256"] != hashes["ee_library"]
            or plan["linked_library_sha256"] != sha(candidate)
            or plan["linked_library_sha256"] == hashes["ee_library"]):
        raise ValueError("invalid isolated VU0 packed candidate")
    return candidate, plan, reference


def prepare_ee_hot_layout(a, hashes, env, library):
    """Relink identical authenticated guest objects; vary only guest input order."""
    from ee_hot_layout import map_addresses, layout_metrics
    import hashlib
    selection, reference = authenticate_p10(a, hashes, env)
    metadata_path = a.profile / "ir" / "ee_functions.json"
    object_dir = a.profile / "objects"
    cache = read_json(a.profile / "translation-cache.json")
    manifest_path = object_dir / "objects.json"
    manifest = read_json(manifest_path)
    if manifest.get("experimental_mixed_pipeline") or manifest.get("optimization_level") != 5:
        raise ValueError("layout requires original O5 object inventory")
    with zipfile.ZipFile(selection) as archive:
        receipt = json.loads(archive.read("selection.json"))
        if (receipt["metadata_sha256"] != hashes["ee_metadata"] or
                archive.read("ee_functions.json") != metadata_path.read_bytes()):
            raise ValueError("layout source metadata differs")
        for name, digest in receipt["modules"].items():
            if (Path(name).name != name or not name.endswith(".ll") or
                    hashlib.sha256(archive.read("ir/" + name)).hexdigest() != digest or
                    cache["ir_hashes"].get(name) != digest or
                    sha(a.profile / "ir" / name) != digest):
                raise ValueError("layout source module differs: " + name)
    # Rank unique modules by first appearance in the cost-ranked capture.
    # Resume owners are candidates, not asserted dynamic ownership.
    order = list(dict.fromkeys(
        name for row in receipt["selected"]
        for name in row["exact_entry_modules"] + row["resume_candidate_modules"]))
    if set(order) != set(receipt["modules"]):
        raise ValueError("layout selected module set differs")
    metadata = read_json(metadata_path)
    symbols = {fn["host_symbol"] for fn in metadata["functions"]
               if Path(fn["ir_path"].replace("\\", "/")).name in set(order)}
    if len(symbols) != len(order):
        raise ValueError("layout module-to-symbol inventory differs")
    order_path = a.out / "ee-hot-link-order.json"
    order_path.write_text(json.dumps(order, indent=2) + "\n", encoding="utf-8")
    cache_base = a.out / "layout-host-cache" / library.name
    before_manifest = sha(manifest_path)
    before_host = None
    results = {}
    for name in ("relinked-control", "hot-layout"):
        output = a.out / name / library.name
        command = [sys.executable, str(Path(__file__).with_name("link_native_objects.py")),
                   str(metadata_path), str(object_dir), str(output),
                   "--cache-base", str(cache_base), "--guest-link-map", "--record-link-identity"]
        if name == "hot-layout":
            command += ["--guest-link-order", str(order_path)]
        with (a.out / (name + "-link.log")).open("wb") as log:
            subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
        link = read_json(output.with_suffix(output.suffix + ".link.json"))
        if (link["library_sha256"] != sha(output) or
                link["function_count"] != len(metadata["functions"]) or
                link["object_count"] != len(manifest["objects"])):
            raise ValueError("layout link inventory differs")
        if name == "hot-layout" and link.get("experimental_guest_link_order") != order:
            raise ValueError("layout ordering receipt differs")
        host = {str(path.relative_to(cache_base.parent)): sha(path)
                for path in cache_base.parent.rglob("*.o")}
        if not host:
            raise ValueError("layout host objects missing")
        if before_host is None:
            before_host = host
        elif before_host != host:
            raise ValueError("layout host objects changed between links")
        map_path = output.with_suffix(".map")
        if link["guest_link_map_sha256"] != sha(map_path):
            raise ValueError("layout map hash differs")
        results[name] = {"link": link, "placement": layout_metrics(
            map_addresses(map_path.read_text(encoding="utf-8", errors="replace"), symbols))}
    if before_manifest != sha(manifest_path):
        raise ValueError("production object manifest changed")
    control = a.out / "relinked-control" / library.name
    candidate = a.out / "hot-layout" / library.name
    x, y = (results[name]["placement"]["entry_span_bytes"]
            for name in ("relinked-control", "hot-layout"))
    plan = {"selected_modules": order, "source_manifest_sha256": before_manifest,
            "host_objects": before_host, "links": results,
            "entry_span_reduction_percent": (1-y/x)*100 if x else None}
    (a.out / "ee-hot-layout-plan.json").write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8")
    if not 0 < y < x or sha(control) == sha(candidate):
        raise ValueError("link order did not reduce mapped hot entry span")
    return control, candidate, plan, reference


def diagnostic_evidence(folder, trace, snapshot_ms):
    stdout = (folder / "stdout.log").read_bytes()
    stderr = (folder / "stderr.log").read_bytes()
    trace_lines = len(re.findall(rb"(?m)^dispatch=\d+ pc=0x[0-9a-fA-F]+ -> ", stdout))
    buffered = b"EE trace output: buffered (64 KiB; flushed at progress checkpoints)" in stdout
    if buffered != trace or bool(trace_lines) != trace:
        raise ValueError("verbose dispatch trace policy not exercised")
    snapshot = re.findall(rb"(?m)^EE report snapshots: every (\d+) ms \(native dispatch slice unchanged\)\r?$", stderr)
    if snapshot != [str(snapshot_ms).encode()]:
        raise ValueError("requested report snapshot interval not selected")
    progress = re.findall(rb"(?m)^EE progress: dispatched=(\d+) [^\r\n]*? report_ms=([0-9.]+) ", stderr)
    if not progress or any(int(b[0]) <= int(a[0]) for a, b in zip(progress, progress[1:])):
        raise ValueError("missing or non-monotonic progress evidence")
    if b"EE progress reporting stride: 8192 (snapshots and history unchanged)" not in stdout:
        raise ValueError("progress reporting cadence changed")
    return {"trace": trace, "snapshot_ms": snapshot_ms, "dispatch_trace_lines": trace_lines,
            "stdout_bytes": len(stdout), "stderr_bytes": len(stderr),
            "progress_samples": len(progress), "last_progress_report_ms": float(progress[-1][1])}


def prepare_host_pgo(a, env, config, inventory_dir, thin_runner, library,
                     reference, guest_hashes, summary):
    """Train a separate Clang host build and retain ThinLTO-only controls."""
    compilers = [arg.split("=", 1)[1] for arg in config
                 if arg.startswith("-DCMAKE_CXX_COMPILER=")]
    if len(compilers) != 1:
        raise ValueError("host PGO requires an explicit configured Clang compiler")
    compiler = Path(compilers[0]).resolve()
    profdata_tool = compiler.with_name("llvm-profdata.exe" if os.name == "nt" else "llvm-profdata")
    if not compiler.is_file() or not profdata_tool.is_file():
        raise ValueError("host PGO requires llvm-profdata beside the configured Clang compiler")
    versions = {}
    for name, tool in (("clang", compiler), ("llvm-profdata", profdata_tool)):
        raw = subprocess.check_output([str(tool), "--version"], env=env, stderr=subprocess.STDOUT)
        versions[name] = raw.decode("utf-8", errors="replace")
    version_numbers = [re.search(r"(?i)\bversion\s+(\d+\.\d+\.\d+)", value)
                       for value in versions.values()]
    if not all(version_numbers) or version_numbers[0][1] != version_numbers[1][1]:
        raise ValueError("Clang and llvm-profdata versions do not match")
    (a.out / "host-pgo-tools.log").write_text(json.dumps(versions, indent=2) + "\n", encoding="utf-8")
    base = [arg for arg in config if arg not in (
        "-DEE_HOST_RUNTIME_IPO=OFF", "-DEE_HOST_RUNTIME_PGO=OFF")]
    base += ["-DEE_HOST_RUNTIME_IPO=ON",
             "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(inventory_dir / "vu1-objects.cmake")]

    def build(mode, profile=None):
        args = [*base, "-DEE_HOST_RUNTIME_PGO=" + mode]
        if profile is not None:
            args.append("-DEE_HOST_RUNTIME_PGO_DATA=" + str(profile))
        for name, command in (
                ("configure", args),
                ("build", ["cmake", "--build", a.out / "host-build", "--config", "Release",
                           "--target", "ee_game_runner", "--parallel", a.jobs, "--verbose"])):
            with (a.out / ("host-pgo-" + mode.lower() + "-" + name + ".log")).open("wb") as log:
                subprocess.run(list(map(str, command)), env=env, stdout=log,
                               stderr=subprocess.STDOUT, check=True)
        marker = ("Host runtime PGO: " + mode + " (Release)").encode()
        log = (a.out / ("host-pgo-" + mode.lower() + "-build.log")).read_bytes()
        flag = b"-fprofile-instr-generate" if mode == "GENERATE" else b"-fprofile-instr-use="
        if (marker not in (a.out / ("host-pgo-" + mode.lower() + "-configure.log")).read_bytes()
                or flag not in log or b"-flto=thin" not in log):
            raise ValueError("missing host PGO/ThinLTO build evidence")
        if mode == "USE" and b"-fprofile-instr-generate" in log:
            raise ValueError("instrumentation leaked into PGO-use build")
        if mode == "USE":
            # Missing static-library coverage is allowed, not hidden.
            # Preserve the diagnostics in the result as well as the raw log.
            summary["host_pgo_unprofiled_warnings"] = [
                line.decode("utf-8", errors="replace") for line in log.splitlines()
                if b"warning:" in line and b"[-Wprofile-instr-unprofiled]" in line]
        return save_runner(a.out / "host-build", a.out / ("runner-pgo-" + mode.lower()))

    generated = build("GENERATE")
    profile_dir = a.out / "host-pgo-profile"
    profile_dir.mkdir()
    raw_profile = profile_dir / "training.profraw"
    merged = profile_dir / "training.profdata"
    training_env = dict(env, LLVM_PROFILE_FILE=str(raw_profile),
                        PS2_VU1_JOIN_AT_FIELD="0", PS2_VU1_BACKGROUND_POLL_STRIDE="1",
                        PS2_VIF1_PREPARE_NARROW_UNPACK="0", PS2_VIF1_REUSE_STAGED_CODE="0",
                        PS2_VIF1_BATCH_VU1_LAUNCHES="1", PS2_VIF1_BATCH_VU1_LIMIT="8",
                        PS2_VIF1_BATCH_VU1_PROBE="0", PS2_VIF1_LAUNCH_SUFFIX_PROFILE="0",
                        PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT="0",
                        PS2_HOST_CORE_PLACEMENT="unrestricted")
    training_env.update(fastmem_environment("baseline"))
    a.runner = generated
    folder = a.out / "host-pgo-training"
    print("Host PGO training replay (excluded from measured comparisons)", flush=True)
    row = run_one(a, library, folder, training_env)
    summary["host_pgo_training"] = row
    row["runner_sha256"] = sha(generated)
    row.update(validate_gameplay(folder, row, a.max_dispatches, a.first_field,
                                 a.last_field, 0, 1, 0, 0, False, 1, 0, 8))
    row["fastmem"] = fastmem_evidence((folder / "stdout.log").read_bytes(), "baseline")
    row["iop_service"] = iop_service_evidence((folder / "stdout.log").read_bytes(),
                                              a.max_dispatches, False, False)
    row["reference_image_match"] = row["image_sha256"] == reference["image_sha256"]
    row["reference_work_match"] = all(row[key] == reference[key] for key in
                                      ("final_fields", "pad_polls", "scripted_polls", "script_steps"))
    # Instrumentation can perturb asynchronous work. Require the recorded
    # script to finish and a comparable field count, but keep image/work
    # discrepancies visible rather than treating training as a benchmark.
    if (row["script_steps"] != reference["script_steps"] or
            abs(row["final_fields"] - reference["final_fields"]) > reference["final_fields"] * .01 or
            row["iop_service"]["debt"] or row["worker"]["controller_wait_calls"]):
        raise ValueError("host PGO training workload or safety gate failed")
    if not raw_profile.is_file() or not raw_profile.stat().st_size:
        raise ValueError("training executable did not emit an instrumentation profile")
    with (a.out / "host-pgo-merge.log").open("wb") as log:
        subprocess.run([str(profdata_tool), "merge", "-o", str(merged), str(raw_profile)],
                       env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
    counts = subprocess.check_output([str(profdata_tool), "show", "--counts", str(merged)],
                                     env=env, stderr=subprocess.STDOUT)
    (a.out / "host-pgo-profile-counts.log").write_bytes(counts)
    for pattern in (rb"Total functions:\s*([0-9]+)", rb"Maximum function count:\s*([0-9]+)"):
        match = re.search(pattern, counts)
        if not match or not int(match[1]):
            raise ValueError("merged host profile has no measured function counts")
    profile_hashes = {"raw": sha(raw_profile), "merged": sha(merged)}
    trained = build("USE", merged)
    if len({sha(thin_runner), sha(generated), sha(trained)}) != 3:
        raise ValueError("host PGO runners must differ")
    dependencies = lambda runner: {path.name: sha(path) for path in runner.parent.glob("*.dll")}
    if any(dependencies(runner) != dependencies(thin_runner) for runner in (generated, trained)):
        raise ValueError("host PGO changed shared dependencies")
    if guest_hashes != {path.relative_to(inventory_dir).as_posix(): sha(path)
                        for path in inventory_dir.rglob("*") if path.is_file()}:
        raise ValueError("host PGO changed P6 guest inputs")
    if profile_hashes != {"raw": sha(raw_profile), "merged": sha(merged)}:
        raise ValueError("host PGO profile changed during compilation")
    summary["host_pgo_build"] = {
        "control_runner_sha256": sha(thin_runner),
        "training_runner_sha256": sha(generated),
        "candidate_runner_sha256": sha(trained),
        "profile_sha256": profile_hashes,
        "shared_dependency_sha256": dependencies(trained),
        "guest_input_sha256": guest_hashes,
        "training_excluded_from_comparisons": True,
        "same_workload_training": True,
        "tool_versions": versions}
    env.pop("LLVM_PROFILE_FILE", None)
    return thin_runner, trained, {"host_pgo_raw": raw_profile, "host_pgo_merged": merged}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("profile", "elf", "disc", "out"):
        p.add_argument("--" + key, type=Path, required=True)
    p.add_argument("--build-dir", type=Path, default=Path("build"))
    inputs = p.add_mutually_exclusive_group(required=True)
    inputs.add_argument("--pad-script")
    inputs.add_argument("--recording", type=Path,
                        help="convert a complete digital-only recording to poll-index holds")
    p.add_argument("--first-field", type=int, default=2250)
    p.add_argument("--last-field", type=int, default=2480)
    p.add_argument("--max-dispatches", type=int, default=40000000)
    p.add_argument("--repeats", type=int, choices=(1, 2, 3), default=2)
    p.add_argument("--jobs", type=int, default=8)
    variants = p.add_mutually_exclusive_group()
    variants.add_argument("--host-ipo", type=Path, metavar="P10_ARCHIVE",
                          help="compare matched Release host runtime builds with IPO off/on")
    variants.add_argument("--ee-fastmem", type=Path, metavar="P10_ARCHIVE",
                          help="compare existing guarded word, scalar and quad RAM paths on P6")
    variants.add_argument("--host-core-placement", type=Path, metavar="P10_ARCHIVE",
                          help="compare unrestricted and separate shared-L3 physical cores for EE/VU1")
    variants.add_argument("--attribute-boundary", type=Path, metavar="P10_ARCHIVE",
                          help="independent P6 shadow horizon and native VU1 overlap diagnostics")
    variants.add_argument("--lean-diagnostics", type=Path, metavar="P10_ARCHIVE",
                          help="compare trace-off and 60s snapshots independently on identical P6 runtime")
    variants.add_argument("--ee-hot-layout", type=Path, metavar="P10_ARCHIVE",
                          help="compare identical freshly relinked EE objects with hot modules grouped first")
    variants.add_argument("--ee-vu0-packed", type=Path, metavar="P10_ARCHIVE",
                          help="compare packed correction on the five hot EE VU0 modules against P6")
    variants.add_argument("--capture-ee-hot-ir", action="store_true",
                          help="one P6 late-game PC profile and authenticated hot EE IR capture")
    variants.add_argument("--attribute-packed", action="store_true",
                          help="diagnose P6 EE phases and compare P6/P8 per-program worker timing")
    variants.add_argument("--extend-packed-correction", action="store_true",
                          help="compare five hot packed-correction modules against the validated two-module P6 inventory")
    variants.add_argument("--iop-service", action="store_true",
                          help="compare quiet IOP turns and SPU2 sub-sample clock independently on the P6 runner")
    variants.add_argument("--packed-correction", action="store_true",
                          help="compare exact packed Booth correction on the two hottest native VU1 programs")
    variants.add_argument("--attribute-batched", action="store_true",
                          help="two diagnostic runs with validated eight-launch batches: EE and worker profiles")
    variants.add_argument("--batch-vu1-limits", nargs="+", type=int, choices=(16, 32),
                          help="compare larger batches against shared 8-launch A/A controls")
    variants.add_argument("--batch-vu1-probe", action="store_true",
                          help="one shadow-only run measuring original and PATH2-relaxed planner eligibility")
    variants.add_argument("--batch-vu1", action="store_true",
                          help="compare bounded same-packet VU1 worker batches")
    variants.add_argument("--reuse-staged-code", action="store_true",
                          help="compare revision-stamped private code snapshots and unchanged code publication")
    variants.add_argument("--prepare-unpack", action="store_true",
                          help="compare input-only narrow UNPACK preparation at stride 1")
    variants.add_argument("--poll-strides", nargs="+", type=int, choices=(8, 32, 64),
                   help="compare these cadences against shared A/A stride-1 controls; all arms use field join off")
    p.add_argument("--host-pgo", action="store_true",
                   help="with --host-ipo, compare trained host PGO against ThinLTO-only controls")
    p.add_argument("--quad-confirm", action="store_true",
                   help="with --ee-fastmem and --repeats 3, counterbalance quad-only vs A/A and measure host CPU time")
    a = p.parse_args()
    if a.host_pgo and not a.host_ipo:
        p.error("--host-pgo requires --host-ipo")
    if a.host_ipo and a.repeats != 3:
        p.error("--host-ipo requires --repeats 3")
    if a.quad_confirm and (not a.ee_fastmem or a.repeats != 3):
        p.error("--quad-confirm requires --ee-fastmem and --repeats 3")
    for key, value in vars(a).items():
        if isinstance(value, Path):
            setattr(a, key, value.resolve())
    if not 0 < a.first_field < a.last_field or not 1 <= a.jobs <= 16:
        p.error("invalid field range or build job count")
    if (a.attribute_batched or a.attribute_packed or a.capture_ee_hot_ir or a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo) and a.max_dispatches <= 5000000:
        p.error("attribution requires more than 5M dispatches")
    if a.poll_strides and len(set(a.poll_strides)) != len(a.poll_strides):
        p.error("duplicate poll strides")
    if a.batch_vu1_limits and len(set(a.batch_vu1_limits)) != len(a.batch_vu1_limits):
        p.error("duplicate batch limits")
    if a.out.exists() or a.out.with_suffix(".zip").exists():
        p.error("use a fresh output directory")
    if any(a.out.is_relative_to(path) or path.is_relative_to(a.out)
           for path in (a.profile, a.disc, a.elf, a.build_dir)):
        p.error("output must not overlap source assets or active build")
    root = Path(__file__).resolve().parents[1]
    a.out.mkdir(parents=True)
    summary = {"schema": "ps2-gameplay-throughput-v1", "visual_review_required": True,
               "cycle_equivalence_required": False, "runs": [], "error": None}
    try:
        library, _, _ = validate_raster_library(a.profile, a.elf)
        config, control = host_configuration(root, a.build_dir, a.out / "host-build")
        if a.host_ipo:
            config += ["-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF",
                       "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=OFF",
                       "-DEE_HOST_RUNTIME_IPO=OFF", "-DEE_HOST_RUNTIME_PGO=OFF"]
        inventory = receipt(control)
        if inventory["register_pilots"] or inventory["interpreter_only"]:
            raise ValueError("unmodified native static inventory required")
        manifest = control.parent / "vu1-objects.cmake"
        if a.recording:
            if a.recording.is_relative_to(a.out):
                raise ValueError("recording must be outside output")
            a.pad_script = recording_script(a.recording.read_text(encoding="utf-8", errors="replace"))
        env = replay_environment(root)
        env.update(PS2_VU1_AOT="static", PS2_VU1_REQUIRE_NATIVE="1", PS2_PAD0_SCRIPT=a.pad_script,
                   PS2_VU1_DETERMINISTIC_JOIN="0",
                   PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="0", PS2_RUNTIME_PROFILE="0",
                   PS2_VU1_WORKER_PROFILE="0", PS2_VU1_NATIVE_OVERLAP_PROFILE="0",
                   PS2_REPORT_CLOCK_STRIDE="256", PS2_SKIP_DISABLED_PROFILE_SCOPES="1",
                   PS2_P5Q_PRESENT_PROGRESS="1", PS2_VU1_MEMO_SHADOW="0",
                   PS2_PROFILE_PCS="0", PS2_PROFILE_HORIZON="0", PS2_REPORT_HOTSPOTS="0",
                   PS2_REPORT_BOUNDARY_TIMING="0")
        env.pop("PS2_VU1_WORKER_PROFILE_WINDOW", None)
        if not env.get("PS2_MEMCARD"):
            raise ValueError("set PS2_MEMCARD to the gameplay memory card")
        card = Path(env["PS2_MEMCARD"]).resolve()
        if not card.is_file() or card.is_relative_to(a.out):
            raise ValueError("memory card must be an existing file outside output")
        inputs = {"elf": a.elf, "ee_library": library, "static_receipt": control,
                  "static_manifest": manifest, "memcard": card}
        if a.recording:
            inputs["recording"] = a.recording
        if a.capture_ee_hot_ir or a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo:
            inputs["translation_cache"] = a.profile / "translation-cache.json"
            inputs["ee_metadata"] = a.profile / "ir" / "ee_functions.json"
        if a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo:
            inputs["p10_capture"] = a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo
        if a.ee_hot_layout:
            inputs["ee_object_manifest"] = a.profile / "objects" / "objects.json"
        hashes = {key: sha(path) for key, path in inputs.items()}
        summary.update(inputs=hashes, pad_script=a.pad_script, reference_rtc=env["PS2_RTC_FIXED_UTC"],
                       requested_fields=[a.first_field, a.last_field], native_programs=len(inventory["programs"]))
        for name, command in (("configure", [*config, "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(manifest)]),
                              ("build", ["cmake", "--build", a.out / "host-build", "--config", "Release",
                                         "--target", "ee_game_runner", "--parallel", a.jobs])):
            with (a.out / (name + ".log")).open("wb") as log:
                subprocess.run(list(map(str, command)), env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
        a.runner = save_runner(a.out / "host-build", a.out / "runner")
        a.timeout_seconds = 600
        summary["runner_sha256"] = sha(a.runner)
        control_runner = a.runner
        candidate_runner = None
        expanded_runner = None
        ipo_runner = None
        candidate_library = None
        relinked_library = None
        p10_reference = None
        if a.packed_correction or a.iop_service or a.extend_packed_correction or a.attribute_packed or a.capture_ee_hot_ir or a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo:
            from vu1_mul_cache import build_inventory
            from build_vu1_aot import table_object_identity
            clang = shutil.which("clang")
            if clang is None:
                fallback = Path(os.environ.get("ProgramFiles", r"C:\\Program Files")) / "LLVM/bin/clang.exe"
                if fallback.is_file():
                    clang = str(fallback)
            if clang is None:
                raise ValueError("control clang is required")
            targets = P6_TARGETS
            candidate = a.out / "packed-correction"
            detail = build_inventory(control, candidate, targets, "packed-correction", clang)
            summary["packed_correction_inventory"] = detail
            changed = [index for index in detail["selected"]
                       if table_object_identity(control.parent / inventory["programs"][index]["object"]) !=
                       table_object_identity(candidate / inventory["programs"][index]["object"])]
            if not changed:
                raise ValueError("packed correction produced no changed native objects")
            summary["packed_correction_changed_objects"] = changed
            for name, command in (("configure-packed", [*config, "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(candidate / "vu1-objects.cmake")]),
                                  ("build-packed", ["cmake", "--build", a.out / "host-build", "--config", "Release",
                                                    "--target", "ee_game_runner", "--parallel", a.jobs])):
                with (a.out / (name + ".log")).open("wb") as log:
                    subprocess.run(list(map(str, command)), env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
            candidate_runner = save_runner(a.out / "host-build", a.out / "runner-packed")
            summary["packed_correction_runner_sha256"] = sha(candidate_runner)
            if a.host_ipo:
                # Preserve the exact P6 guest inventory while rebuilding only
                # the host targets in the isolated configuration.
                guest_inputs = sorted(path for path in candidate.rglob("*") if path.is_file())
                guest_hashes = {path.relative_to(candidate).as_posix(): sha(path)
                                for path in guest_inputs}
                ipo_config = [arg for arg in config if arg != "-DEE_HOST_RUNTIME_IPO=OFF"]
                ipo_config += ["-DEE_HOST_RUNTIME_IPO=ON",
                               "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(candidate / "vu1-objects.cmake")]
                for name, command in (
                        ("configure-ipo", ipo_config),
                        ("build-ipo", ["cmake", "--build", a.out / "host-build", "--config", "Release",
                                       "--target", "ee_game_runner", "--parallel", a.jobs, "--verbose"])):
                    with (a.out / (name + ".log")).open("wb") as log:
                        subprocess.run(list(map(str, command)), env=env, stdout=log,
                                       stderr=subprocess.STDOUT, check=True)
                if b"Host runtime IPO: ee_core iop_cpu ee_game_runner (Release)" not in (
                        a.out / "configure-ipo.log").read_bytes():
                    raise ValueError("host IPO configuration marker missing")
                ipo_runner = save_runner(a.out / "host-build", a.out / "runner-ipo")
                if sha(ipo_runner) == sha(candidate_runner):
                    raise ValueError("IPO runner identical to control")
                dependencies = lambda runner: {path.name: sha(path)
                    for path in runner.parent.glob("*.dll")}
                if dependencies(candidate_runner) != dependencies(ipo_runner):
                    raise ValueError("host IPO changed shared dependencies")
                if guest_hashes != {path.relative_to(candidate).as_posix(): sha(path)
                                    for path in candidate.rglob("*") if path.is_file()}:
                    raise ValueError("host IPO changed P6 guest inputs")
                shutil.copy2(a.out / "host-build" / "CMakeFiles" / "rules.ninja", a.out / "host-ipo-rules.log")
                summary["host_ipo_build"] = {
                    "control_runner_sha256": sha(candidate_runner),
                    "candidate_runner_sha256": sha(ipo_runner),
                    "guest_input_sha256": guest_hashes,
                    "shared_dependency_sha256": dependencies(ipo_runner),
                    "targets": ["ee_core", "iop_cpu", "ee_game_runner"]}
            if a.extend_packed_correction or a.attribute_packed:
                if len(changed) != len(P6_TARGETS):
                    raise ValueError("P6 control did not reproduce both changed native objects")
                expanded = a.out / "packed-correction-expanded"
                expanded_detail = build_inventory(
                    control, expanded, P6_TARGETS | P8_EXTRA_TARGETS,
                    "packed-correction", clang)
                summary["expanded_packed_correction_inventory"] = expanded_detail
                common = set(detail["selected"])
                extra = set(expanded_detail["selected"]) - common
                if (not common <= set(expanded_detail["selected"]) or
                        len(extra) != len(P8_EXTRA_TARGETS) or
                        expanded_detail["table_sha256"] != detail["table_sha256"]):
                    raise ValueError("expanded packed correction inventory mismatch")
                changed_extra = []
                for index, program in enumerate(inventory["programs"]):
                    before = candidate / program["object"]
                    after = expanded / program["object"]
                    before_ir = candidate / "ir" / f"program_{index}.ll"
                    after_ir = expanded / "ir" / f"program_{index}.ll"
                    if index in extra:
                        if table_object_identity(before) != table_object_identity(after):
                            changed_extra.append(index)
                    elif (sha(before_ir) != sha(after_ir) or
                            table_object_identity(before) != table_object_identity(after)):
                        raise ValueError("non-target P6 object or IR differs: " + program["object"])
                if not changed_extra:
                    raise ValueError("no incremental native object change")
                summary["expanded_packed_correction_changed_objects"] = changed_extra
                for name, command in (
                        ("configure-expanded", [*config, "-DEE_VU1_AOT_STATIC_MANIFEST=" +
                                                str(expanded / "vu1-objects.cmake")]),
                        ("build-expanded", ["cmake", "--build", a.out / "host-build",
                                            "--config", "Release", "--target",
                                            "ee_game_runner", "--parallel", a.jobs])):
                    with (a.out / (name + ".log")).open("wb") as log:
                        subprocess.run(list(map(str, command)), env=env, stdout=log,
                                       stderr=subprocess.STDOUT, check=True)
                expanded_runner = save_runner(a.out / "host-build", a.out / "runner-expanded")
                summary["expanded_packed_correction_runner_sha256"] = sha(expanded_runner)
                if sha(expanded_runner) == sha(candidate_runner):
                    raise ValueError("expanded runner identical to P6")
        if a.host_ipo:
            if len(changed) != len(P6_TARGETS):
                raise ValueError("P6 control did not reproduce both native object changes")
            arms = [(name, 0, 1, 0, 0) for name in ("baseline", "control", "candidate")]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0", PS2_EE_REUSE_EVENT_BUDGET="0",
                       PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0")
            _, p10_reference = authenticate_p10(a, hashes, env)
            summary["p10_reference_image_sha256"] = p10_reference["image_sha256"]
            if a.host_pgo:
                # P18's verified IPO runner is now the A/A control.
                # Train separately; never time the instrumented executable
                # as part of the performance comparison.
                candidate_runner, ipo_runner, pgo_inputs = prepare_host_pgo(
                    a, env, config, candidate, ipo_runner, library,
                    p10_reference, guest_hashes, summary)
                inputs.update(pgo_inputs)
                hashes.update({key: sha(path) for key, path in pgo_inputs.items()})
        elif a.ee_fastmem:
            if len(changed) != len(P6_TARGETS):
                raise ValueError("P6 control did not reproduce both native object changes")
            names = ("baseline", "control", "quad") if a.quad_confirm else (
                "baseline", "control", "word", "scalar", "quad")
            arms = [(name, 0, 1, 0, 0) for name in names]
            summary["quad_confirmation"] = a.quad_confirm
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0", PS2_EE_REUSE_EVENT_BUDGET="0",
                       PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0")
            selection, p10_reference = authenticate_p10(a, hashes, env)
            with zipfile.ZipFile(selection) as archive:
                capture_receipt = json.loads(archive.read("selection.json"))
                summary["fastmem_static_inventory"] = static_fastmem_inventory(
                    archive, capture_receipt, a.profile / "ir")
            summary["p10_reference_image_sha256"] = p10_reference["image_sha256"]
        elif a.host_core_placement:
            if len(changed) != len(P6_TARGETS):
                raise ValueError("P6 control did not reproduce both native object changes")
            arms = [(name, 0, 1, 0, 0) for name in ("baseline", "control", "candidate")]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0", PS2_EE_REUSE_EVENT_BUDGET="0",
                       PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0")
            _, p10_reference = authenticate_p10(a, hashes, env)
            summary["p10_reference_image_sha256"] = p10_reference["image_sha256"]
        elif a.attribute_boundary:
            if len(changed) != len(P6_TARGETS):
                raise ValueError("P6 control did not reproduce both native object changes")
            arms = [(name, 0, 1, 0, 0) for name in ("horizon", "native-overlap")]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0", PS2_EE_REUSE_EVENT_BUDGET="0",
                       PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0")
            _, p10_reference = authenticate_p10(a, hashes, env)
            summary["p10_reference_image_sha256"] = p10_reference["image_sha256"]
        elif a.lean_diagnostics:
            if len(changed) != len(P6_TARGETS):
                raise ValueError("P6 control did not reproduce both native object changes")
            arms = [(name, 0, 1, 0, 0) for name in ("baseline", "control", "trace-off", "snapshot-60s")]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0", PS2_TRACE_BUFFERED="1",
                       PS2_REPORT_SNAPSHOT_MS="2000", PS2_REPORT_PROGRESS_EVERY="8192")
            _, p10_reference = authenticate_p10(a, hashes, env)
            summary["p10_reference_image_sha256"] = p10_reference["image_sha256"]
        elif a.ee_hot_layout:
            if len(changed) != len(P6_TARGETS):
                raise ValueError("P6 control did not reproduce both native object changes")
            arms = [(name, 0, 1, 0, 0) for name in ("baseline", "control", "candidate", "original")]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0")
            relinked_library, candidate_library, plan, p10_reference = prepare_ee_hot_layout(
                a, hashes, env, library)
            summary["ee_hot_layout_plan"] = plan
            summary["p10_reference_image_sha256"] = p10_reference["image_sha256"]
            inputs["relinked_ee_library"] = relinked_library
            inputs["candidate_ee_library"] = candidate_library
            hashes.update(relinked_ee_library=sha(relinked_library),
                          candidate_ee_library=sha(candidate_library))
        elif a.ee_vu0_packed:
            if len(changed) != len(P6_TARGETS):
                raise ValueError("P6 control did not reproduce both native object changes")
            arms = [(name, 0, 1, 0, 0) for name in ("baseline", "control", "candidate")]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0")
            candidate_library, plan, p10_reference = prepare_ee_vu0_packed(a, hashes, env, library)
            summary["ee_vu0_packed_plan"] = plan
            summary["p10_reference_image_sha256"] = p10_reference["image_sha256"]
            inputs["candidate_ee_library"] = candidate_library
            hashes["candidate_ee_library"] = sha(candidate_library)
        elif a.capture_ee_hot_ir:
            if len(changed) != len(P6_TARGETS):
                raise ValueError("P6 control did not reproduce both native object changes")
            arms = [("ee-pc-profile", 0, 1, 0, 0)]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_RUNTIME_PROFILE="1", PS2_PROFILE_EE_PHASES="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_PCS="1",
                       PS2_PROFILE_PCS_FIRST=str(a.max_dispatches - 5000000 + 1),
                       PS2_PROFILE_PCS_LAST=str(a.max_dispatches - 500000))
        elif a.extend_packed_correction or a.attribute_packed:
            names = ("ee-profile", "vu1-profile", "vu1-expanded-profile") if a.attribute_packed else (
                "baseline", "control", "candidate")
            arms = [(name, 0, 1, 0, 0) for name in names]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0")
        elif a.iop_service:
            # All arms use the exact same isolated P6 runner and inventory.
            arms = [(name, 0, 1, 0, 0) for name in ("baseline", "control", "quiet", "spu2-clock")]
            env.update(PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
                       PS2_IOP_FAST_QUIET_TURNS="0", PS2_SPU2_CLOCK_FAST_PATH="0",
                       PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                       PS2_PROFILE_EE_PHASES="0")
        elif a.attribute_batched:
            arms = [("ee-profile", 0, 1, 0, 0), ("vu1-profile", 0, 1, 0, 0)]
        elif a.batch_vu1_limits:
            arms = [("baseline", 0, 1, 0, 0), ("control", 0, 1, 0, 0)] + [
                (f"batch-{limit}", 0, 1, 0, 0) for limit in a.batch_vu1_limits]
        elif a.batch_vu1_probe:
            arms = [("probe", 0, 1, 0, 0)]
        elif a.batch_vu1 or a.packed_correction:
            arms = [("baseline", 0, 1, 0, 0), ("control", 0, 1, 0, 0), ("candidate", 0, 1, 0, 0)]
        elif a.reuse_staged_code:
            arms = [("baseline", 0, 1, 0, 0), ("control", 0, 1, 0, 0), ("candidate", 0, 1, 0, 1)]
        elif a.prepare_unpack:
            arms = [("baseline", 0, 1, 0, 0), ("control", 0, 1, 0, 0), ("candidate", 0, 1, 1, 0)]
        elif a.poll_strides:
            arms = [("baseline", 0, 1, 0, 0), ("control", 0, 1, 0, 0)] + [
                (f"poll-{stride}", 0, stride, 0, 0) for stride in a.poll_strides]
        else:
            arms = [("baseline", 1, 1, 0, 0), ("control", 1, 1, 0, 0), ("candidate", 0, 1, 0, 0)]
        arms = [(*arm, int(bool(a.host_ipo or a.ee_fastmem or a.host_core_placement or a.attribute_boundary or a.lean_diagnostics or a.ee_hot_layout or a.ee_vu0_packed) or a.capture_ee_hot_ir or a.attribute_batched or a.attribute_packed or a.packed_correction or a.iop_service or a.extend_packed_correction or bool(a.batch_vu1_limits) or (a.batch_vu1 and arm[0] == "candidate")),
                 int(arm[0].split("-")[1]) if arm[0].startswith("batch-") else 8)
                for arm in arms]
        summary["arms"] = arms
        for repeat in range(1, (1 if a.batch_vu1_probe or a.attribute_batched or a.attribute_packed or a.capture_ee_hot_ir or a.attribute_boundary else a.repeats) + 1):
            group = []
            scheduled_arms = quad_confirmation_order(arms, repeat, "candidate" if a.host_ipo else "quad") if (a.quad_confirm or a.host_ipo) else arms
            if a.quad_confirm or a.host_ipo:
                summary.setdefault("execution_order", []).append([arm[0] for arm in scheduled_arms])
            for name, join, stride, prepare_unpack, reuse_code, batch_vu1, batch_limit in scheduled_arms:
                folder = a.out / f"r{repeat}-{name}"
                print(f"Gameplay r{repeat} {name}: field join={join} poll stride={stride} prepare unpack={prepare_unpack} reuse code={reuse_code} batch VU1={batch_vu1} limit={batch_limit}", flush=True)
                arm_env = dict(env, PS2_VU1_JOIN_AT_FIELD=str(join),
                              PS2_VU1_BACKGROUND_POLL_STRIDE=str(stride),
                              PS2_VIF1_PREPARE_NARROW_UNPACK=str(prepare_unpack),
                              PS2_VIF1_REUSE_STAGED_CODE=str(reuse_code),
                              PS2_VIF1_BATCH_VU1_LAUNCHES=str(batch_vu1),
                              PS2_VIF1_BATCH_VU1_LIMIT=str(batch_limit),
                              PS2_VIF1_BATCH_VU1_PROBE=str(int(a.batch_vu1_probe)),
                              PS2_VIF1_LAUNCH_SUFFIX_PROFILE=str(int(a.reuse_staged_code)),
                              PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT="0")
                if a.attribute_batched or a.attribute_packed:
                    ee_profile = name == "ee-profile"
                    arm_env.update(PS2_RUNTIME_PROFILE=str(int(ee_profile)),
                                   PS2_PROFILE_EE_PHASES=str(int(ee_profile)),
                                   PS2_PROFILE_IOP_SERVICE=str(int(ee_profile)),
                                   PS2_PROFILE_IOP_KERNEL=str(int(ee_profile)),
                                   PS2_VU1_WORKER_PROFILE=str(int(not ee_profile)),
                                   PS2_VU1_NATIVE_OVERLAP_PROFILE="0")
                    if not ee_profile:
                        arm_env["PS2_VU1_WORKER_PROFILE_WINDOW"] = (
                            f"{a.max_dispatches - 5000000},{a.max_dispatches - 500000}")
                # No inherited affinity setting may leak into another arm.
                arm_env.pop("PS2_HOST_CORE_PLACEMENT", None)
                if a.host_ipo:
                    arm_env.update(fastmem_environment("baseline"))
                    arm_env["PS2_HOST_CORE_PLACEMENT"] = "unrestricted"
                if a.ee_fastmem:
                    arm_env.update(fastmem_environment(name))
                    if a.quad_confirm:
                        arm_env["PS2_HOST_CORE_PLACEMENT"] = "unrestricted"
                if a.host_core_placement:
                    arm_env["PS2_HOST_CORE_PLACEMENT"] = "shared-l3" if name == "candidate" else "unrestricted"
                if a.attribute_boundary:
                    arm_env.update(PS2_PROFILE_HORIZON=str(int(name == "horizon")),
                                   PS2_VU1_NATIVE_OVERLAP_PROFILE=str(int(name == "native-overlap")))
                if a.lean_diagnostics:
                    arm_env["PS2_REPORT_SNAPSHOT_MS"] = "60000" if name == "snapshot-60s" else "2000"
                if a.iop_service:
                    arm_env.update(PS2_IOP_FAST_QUIET_TURNS=str(int(name == "quiet")),
                                   PS2_SPU2_CLOCK_FAST_PATH=str(int(name == "spu2-clock")))
                if a.host_ipo:
                    a.runner = ipo_runner if name == "candidate" else candidate_runner
                elif a.extend_packed_correction or a.attribute_packed:
                    a.runner = expanded_runner if name in ("candidate", "vu1-expanded-profile") else candidate_runner
                else:
                    a.runner = (candidate_runner if a.ee_fastmem or a.host_core_placement or a.attribute_boundary or a.lean_diagnostics or a.ee_hot_layout or a.ee_vu0_packed or a.capture_ee_hot_ir or a.iop_service or
                                (a.packed_correction and name == "candidate") else control_runner)
                if a.ee_hot_layout:
                    arm_library = (candidate_library if name == "candidate" else
                                   library if name == "original" else relinked_library)
                else:
                    arm_library = candidate_library if a.ee_vu0_packed and name == "candidate" else library
                trace = not (a.lean_diagnostics and name == "trace-off")
                row = run_one(a, arm_library, folder, arm_env, trace=trace)
                if a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo:
                    row["ee_library_sha256"] = sha(arm_library)
                if a.packed_correction or a.iop_service or a.extend_packed_correction or a.attribute_packed or a.capture_ee_hot_ir or a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo:
                    row["runner_sha256"] = sha(a.runner)
                row.update(repeat=repeat, arm=name, field_join=join, poll_stride=stride,
                           prepare_unpack=prepare_unpack, reuse_staged_code=reuse_code,
                           batch_vu1=batch_vu1, batch_limit=batch_limit,
                           batch_vu1_probe=int(a.batch_vu1_probe), folder=folder.name)
                summary["runs"].append(row)
                try:
                    row.update(validate_gameplay(folder, row, a.max_dispatches,
                                                 a.first_field, a.last_field, join, stride, prepare_unpack,
                                                 reuse_code, a.reuse_staged_code, batch_vu1,
                                                 int(a.batch_vu1_probe), batch_limit))
                    if a.attribute_batched or a.attribute_packed:
                        profile_arm = "ee-profile" if name == "ee-profile" else "vu1-profile"
                        row["attribution"] = profile_attribution(folder, profile_arm, a.max_dispatches)
                    if a.extend_packed_correction or a.attribute_packed:
                        row["packed_target_work"] = packed_target_work(
                            read_json(folder / "report.json"), P6_TARGETS | P8_EXTRA_TARGETS)
                        row["iop_service"] = iop_service_evidence(
                            (folder / "stdout.log").read_bytes(), a.max_dispatches, False, False)
                    if a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.attribute_boundary or a.host_core_placement or a.ee_fastmem or a.host_ipo:
                        row["packed_target_work"] = packed_target_work(
                            read_json(folder / "report.json"), P6_TARGETS)
                        row["iop_service"] = iop_service_evidence(
                            (folder / "stdout.log").read_bytes(), a.max_dispatches, False, False)
                        row["reference_image_match"] = row["image_sha256"] == p10_reference["image_sha256"]
                        row["reference_work_match"] = all(
                            row[key] == p10_reference[key] for key in
                            ("final_fields", "pad_polls", "scripted_polls", "script_steps"))
                        row["reference_native_pair_delta_percent"] = (
                            (row["native_pairs"] / p10_reference["native_pairs"] - 1) * 100)
                        row["reference_vif_start_delta_percent"] = (
                            (row["vif1_starts"] / p10_reference["vif1_starts"] - 1) * 100)
                    if a.ee_fastmem:
                        row["fastmem"] = fastmem_evidence((folder / "stdout.log").read_bytes(), name)
                        if a.quad_confirm:
                            row["host_core"] = host_core_evidence(
                                (folder / "stdout.log").read_bytes(), "unrestricted")
                    if a.host_ipo:
                        row["fastmem"] = fastmem_evidence((folder / "stdout.log").read_bytes(), "baseline")
                        row["host_core"] = host_core_evidence(
                            (folder / "stdout.log").read_bytes(), "unrestricted")
                    if a.host_core_placement:
                        row["host_core"] = host_core_evidence(
                            (folder / "stdout.log").read_bytes(), arm_env["PS2_HOST_CORE_PLACEMENT"])
                    if a.attribute_boundary:
                        if name == "horizon":
                            if row["worker"]["native_overlap_profile"]:
                                raise ValueError("overlap profile enabled in horizon arm")
                            row["boundary_attribution"] = horizon_evidence(
                                (folder / "stderr.log").read_bytes())
                        else:
                            if b"EE horizon: shadow_only=" in (folder / "stderr.log").read_bytes():
                                raise ValueError("horizon profile enabled in overlap arm")
                            row["boundary_attribution"] = overlap_evidence(row["worker"])
                    if a.lean_diagnostics:
                        row["diagnostics"] = diagnostic_evidence(
                            folder, trace, int(arm_env["PS2_REPORT_SNAPSHOT_MS"]))
                    if a.iop_service:
                        row["iop_service"] = iop_service_evidence(
                            (folder / "stdout.log").read_bytes(), a.max_dispatches,
                            name == "quiet", name == "spu2-clock")
                except (OSError, KeyError, ValueError) as error:
                    row["error"] = str(error)
                    raise ValueError(f"{folder.name}: {error}") from error
                group.append(row)
            if a.quad_confirm or a.host_ipo:
                # Comparisons use named controls, regardless of execution order.
                names = ("baseline", "control", "candidate" if a.host_ipo else "quad")
                group.sort(key=lambda row: names.index(row["arm"]))
            if a.attribute_boundary:
                summary["attribution_only"] = True
                summary["boundary_attribution"] = {
                    row["arm"]: row["boundary_attribution"] for row in group}
                summary["reference_images_match"] = all(row["reference_image_match"] for row in group)
                summary["reference_work_matches"] = all(row["reference_work_match"] for row in group)
                continue
            if a.capture_ee_hot_ir:
                summary["attribution_only"] = True
                summary["ee_hot_ir"] = capture_hot_ee_ir(a, a.out / group[0]["folder"], root)
                continue
            if a.attribute_batched or a.attribute_packed:
                summary["attribution_only"] = True
                if a.attribute_packed:
                    summary["packed_profile_comparison"] = compare_packed_profiles(
                        group[1]["attribution"], group[2]["attribution"])
                continue
            if a.batch_vu1_probe:
                summary["batch_probe"] = group[0]["batch_probe"]
                continue
            group_result = {}
            for candidate in group[2:]:
                comparison = {}
                for key in ("guest_fields_per_second", "presents_per_second"):
                    x, y, z = (row["window"][key] for row in (group[0], group[1], candidate))
                    mean = statistics.mean((x, y))
                    comparison[key] = {"aa_percent": abs(x-y)/mean*100, "gain_percent": (z-mean)/mean*100}
                if candidate["final_dispatch_window"] is not None:
                    for key in ("guest_fields_per_second", "presents_per_second"):
                        x, y, z = (row["final_dispatch_window"][key]
                                   for row in (group[0], group[1], candidate))
                        mean = statistics.mean((x, y))
                        comparison["final_dispatch_" + key] = {
                            "aa_percent": abs(x-y)/mean*100, "gain_percent": (z-mean)/mean*100}
                comparison["batch_vu1_exercised"] = candidate["extra_launches"] > 0
                comparison["worker_submissions_avoided"] = candidate["extra_launches"]
                jobs = statistics.mean(row["worker"]["submitted_jobs"] for row in group[:2])
                comparison["worker_submission_reduction_vs_controls_percent"] = (
                    (jobs - candidate["worker"]["submitted_jobs"]) / jobs * 100 if jobs else None)
                comparison["prepared_unpack_exercised"] = candidate["prepared_unpack_commands"] > 0
                comparison["staged_code_reuse_exercised"] = candidate["staged_code_reuses"] > 0
                comparison["staged_code_bytes_not_copied"] = candidate["staged_code_reuses"] * 16384
                polls = statistics.mean(row["worker"]["controller_poll_calls"] for row in group[:2])
                comparison["poll_reduction_percent"] = (polls - candidate["worker"]["controller_poll_calls"]) / polls * 100 if polls else None
                if a.iop_service:
                    evidence = candidate["iop_service"]
                    key = "quiet_advances" if candidate["arm"] == "quiet" else "spu2_clock_fast_advances"
                    comparison["iop_optimization_exercised"] = evidence[key] > 0
                    comparison["iop_optimization_advances"] = evidence[key]
                    x, y, z = (row["wall_seconds"] for row in (group[0], group[1], candidate))
                    mean = statistics.mean((x, y))
                    comparison["wall_seconds"] = {"aa_percent": abs(x-y)/mean*100,
                                                   "gain_percent": (mean-z)/mean*100}
                if a.extend_packed_correction or a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.host_core_placement or a.ee_fastmem or a.host_ipo:
                    for key, values in (
                            ("wall_seconds", [row["wall_seconds"] for row in
                                              (group[0], group[1], candidate)]),
                            ("worker_execution_ns", [row["worker"]["worker_execution_ns"] for row in
                                                     (group[0], group[1], candidate)])):
                        x, y, z = values
                        mean = statistics.mean((x, y))
                        if mean <= 0:
                            raise ValueError("missing performance measurement: " + key)
                        comparison[key] = {"aa_percent": abs(x-y)/mean*100,
                                           "gain_percent": (mean-z)/mean*100}
                if a.ee_vu0_packed or a.ee_hot_layout or a.lean_diagnostics or a.host_core_placement or a.ee_fastmem or a.host_ipo:
                    comparison["reference_images_match"] = all(row["reference_image_match"] for row in group)
                    comparison["reference_work_matches"] = all(row["reference_work_match"] for row in group)
                if a.ee_fastmem or a.host_ipo:
                    comparison["fastmem"] = candidate["fastmem"]
                    comparison.update(fastmem_comparability(group[:2], candidate))
                    if a.quad_confirm or a.host_ipo:
                        comparison["host_core"] = candidate["host_core"]
                        for key in ("ee_cpu_100ns", "vu1_cpu_100ns", "process_cpu_100ns"):
                            x, y, z = (row["host_core"][key] for row in (group[0], group[1], candidate))
                            mean = statistics.mean((x, y))
                            comparison[key] = {"aa_percent": abs(x-y)/mean*100,
                                               "gain_percent": (mean-z)/mean*100}
                if a.host_core_placement:
                    comparison["host_core"] = candidate["host_core"]
                    for key in ("ee_cpu_100ns", "vu1_cpu_100ns", "process_cpu_100ns"):
                        x, y, z = (row["host_core"][key] for row in (group[0], group[1], candidate))
                        mean = statistics.mean((x, y))
                        comparison[key] = {"aa_percent": abs(x-y)/mean*100,
                                           "gain_percent": (mean-z)/mean*100}
                if a.lean_diagnostics:
                    comparison["diagnostics"] = candidate["diagnostics"]
                group_result[candidate["arm"]] = comparison
            summary.setdefault("comparisons", []).append(group_result if a.poll_strides or a.batch_vu1_limits or a.iop_service or a.ee_hot_layout or a.lean_diagnostics or a.ee_fastmem else group_result["candidate"])
        if hashes != {key: sha(path) for key, path in inputs.items()} or inventory != receipt(control):
            raise ValueError("source assets changed")
    except (OSError, KeyError, ValueError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        summary["error"] = str(error)
    result = a.out / "gameplay-throughput.json"
    result.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    with zipfile.ZipFile(a.out.with_suffix(".zip"), "x", zipfile.ZIP_DEFLATED) as z:
        for path in [result, *a.out.glob("*.log"),
                     *a.out.glob("host-pgo-training/*"),
                     *a.out.glob("host-pgo-profile/*.profraw"), *a.out.glob("host-pgo-profile/*.profdata"),
                     *a.out.glob("packed-correction/p5t-inventory.json"),
                     *a.out.glob("packed-correction-expanded/p5t-inventory.json"),
                     *a.out.glob("ee-hot-ir.zip"), *a.out.glob("ee-hot-profile-input.zip"),
                     *a.out.glob("ee-vu0-packed/helper-plan.json"),
                     *a.out.glob("ee-hot-link-order.json"), *a.out.glob("ee-hot-layout-plan.json"),
                     *a.out.glob("relinked-control/*.link.json"), *a.out.glob("hot-layout/*.link.json"),
                     *a.out.glob("relinked-control/*.map"), *a.out.glob("hot-layout/*.map"),
                     *(path for row in summary["runs"] for path in (a.out / row["folder"]).rglob("*") if path.is_file())]:
            z.write(path, path.relative_to(a.out).as_posix())
    print("Gameplay comparison archive:", a.out.with_suffix(".zip"), flush=True)
    return int(summary["error"] is not None)


if __name__ == "__main__":
    raise SystemExit(main())
