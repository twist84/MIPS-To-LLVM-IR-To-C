#!/usr/bin/env python3
"""Isolated post-patch host PGO rebuild and matched relaxed-runtime experiments."""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import time
import zipfile

import vu1_fmac_outline as outline
import spu2_phase_experiment as phase
import host_target_experiment as target
import host_opt_experiment as host_opt
import native_mul_experiment as native_mul
import vu1_final_retail as final_vu1
import ee_transfer_replay as ee_feedback
import ee_replay_targets as ee_targets
import ee_retail_entries as ee_retail
import ee_late_profile as ee_late
import launch_ps2_data_patch as launch
import launch_ps2_optimized_patch as optimized
import prepare_ps2_patch_runtime as runtime_pair
import replay_ps2_patch_optimization as replay
import replay_ps2_patch_host_pgo as host
from replay_ee_dedup_experiment import late_execution_window
from replay_ee_graphics_profile import normalize
from replay_ps2_patch_guest_pgo import NATIVE_PRIOR_SHA
from run_gameplay_throughput import recording_script
from vu1_clz_experiment import inventory_hashes
from vu1_register_pilot import host_configuration, save_runner


def require(condition, message):
    if not condition:
        raise ValueError(message)


def matrix():
    """Separate headless scheduler, unlimited presentation and locked pacing."""
    deterministic = {}
    field_join = {"PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN": "0",
                  "PS2_VIF1_DETERMINISTIC_BATCH": "0"}
    unrestricted = dict(field_join, PS2_VU1_JOIN_AT_FIELD="0")
    groups = [
        ("scheduler", False, 0, [
            ("deterministic", deterministic),
            ("field-join", field_join),
            ("unrestricted", unrestricted),
            ("stride32", dict(unrestricted, PS2_VU1_BACKGROUND_POLL_STRIDE="32")),
            ("backoff32", dict(unrestricted, PS2_VU1_BACKGROUND_POLL_BACKOFF="32")),
        ]),
        ("presentation", True, 0, [
            ("full", deterministic),
            ("interval2", {"PS2_GS_PRESENT_INTERVAL": "2"}),
            ("interval3", {"PS2_GS_PRESENT_INTERVAL": "3"}),
        ]),
        ("locked", True, 100, [
            ("full", deterministic),
            ("adaptive", {"PS2_GS_ADAPTIVE_PRESENT": "1"}),
        ]),
    ]
    for group, window, speed, arms in groups:
        for repeat, order in enumerate((arms, list(reversed(arms))), 1):
            for name, flags in order:
                yield group, repeat, name, window, speed, flags


P4_SHA = "238019a8891e8b9d2a1f954e6357725ac0a1688084bd89bee622cb7f9d6d1790"


def p5_matrix():
    field = {"PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN": "0",
             "PS2_VIF1_DETERMINISTIC_BATCH": "0"}
    arms = [("field-join", field)]
    arms.extend(("quantum" + str(q), dict(field, PS2_IOP_IDLE_SERVICE_QUANTUM=str(q)))
                for q in (8, 32, 64))
    for repeat, order in enumerate((arms, list(reversed(arms))), 1):
        for name, flags in order:
            yield "iop-quantum", repeat, name, True, 0, flags


def iop_quantum_evidence(stdout, quantum):
    lines = stdout.splitlines()
    require(f"IOP idle service quantum: {quantum}" in lines, "IOP quantum not configured")
    matches = re.findall(r"(?m)^IOP idle quantum totals: deferred=(\d+) "
                         r"max_deferred_debt=(\d+) terminal_debt=(\d+)\r?$", stdout)
    require(len(matches) == 1, "missing IOP quantum totals")
    deferred, maximum, debt = map(int, matches[0])
    require(maximum < quantum and debt == 0 and ((deferred == 0) == (maximum == 0)),
            "IOP deferred debt accounting mismatch")
    return {"deferred": deferred, "max_deferred_debt": maximum, "terminal_debt": debt}


def read_p4(path):
    require(replay.digest(path) == P4_SHA, "P4 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P4 archive CRC failure")
        receipt = json.loads(archive.read("relaxed-p4.json"))
        require(receipt["schema"] == "ps2-relaxed-runtime-p4-v1" and
                receipt["error"] is None and len(receipt["runs"]) == 15,
                "P4 matrix incomplete")
        rows = [row for row in receipt["runs"] if row["suite"] == "throughput" and
                row["arm"] == "field-join"]
        require(len(rows) == 2 and all(row["fields"] == 2508 and
                host.sha_bytes(archive.read(row["folder"] + "/gs-webgpu.ppm")) ==
                row["raw_sha256"] for row in rows) and rows[0]["raw_sha256"] == rows[1]["raw_sha256"],
                "P4 control evidence differs")
    return receipt, rows[0]["raw_sha256"]


def validate_retained_pair(pair, elf, patches, accepted, *, archived_auth=None):
    """Read-only experiment admission: the accepted archive pins the old pair.

    Never substitute the old link source map into ordinary launcher validation.
    The exact accepted receipt authenticates historical build provenance; every
    file, projected ELF, plan, link receipt and current target is checked again.
    """
    pub = runtime_pair.pub
    expected = accepted["authentication"]["pair_receipt_sha256"]
    require(pub.digest(pair, "runtime-pair.json") == expected,
            "retained runtime-pair receipt differs from accepted P6e.4h evidence")
    record = runtime_pair.ir.read_json(pair / "runtime-pair.json")
    inputs = record["inputs"]
    game, projection = pub.authenticate_projection(elf, patches, pair)
    require(record["schema"] == runtime_pair.SCHEMA and record["complete"] is True and
            record["runtime_launch_allowed"] is False and
            record["key"] == runtime_pair.digest_json(inputs) and
            record["key"] == accepted["authentication"]["pair"] and
            pair.name == "runtime-pair-" + record["key"][:24] and
            inputs["game"] == game and inputs["projection"] == projection,
            "retained runtime pair identity or projection differs")
    require(inputs["target"] == pub.native_identity(inputs["opt"]),
            "retained guest native target differs")
    recorded = inputs["link"]
    if archived_auth is None:
        current = pub.link_identity()
        require(isinstance(recorded.get("sources"), dict) and isinstance(current.get("sources"), dict) and
                runtime_pair.link_identity_matches(dict(recorded, sources=current["sources"]),
                                                   current, runtime=True),
                "retained guest link tooling or toolchain differs (excluding historical source map)")
    else:
        # Only the retained-P20 binary experiment supplies this independent
        # authentication from its SHA-256-pinned archive. No compiler or
        # linker is invoked, so current tool availability is irrelevant.
        require(host.without_runner(archived_auth) ==
                host.without_runner(accepted["authentication"]) and
                archived_auth["pair_receipt_sha256"] == expected and
                archived_auth["pair"] == record["key"] and
                isinstance(recorded.get("sources"), dict) and
                isinstance(recorded.get("toolchain"), dict),
                "archived P20 pair provenance differs")
    require(record["files"] == {name: pub.digest(pair, name) for name in runtime_pair.FILES} and
            record["files"]["original.elf"] == projection["original_elf"]["sha256"] and
            record["files"]["patched.elf"] == projection["projected_elf"]["sha256"] and
            (pair / runtime_pair.PLAN).read_bytes() == runtime_pair.plan_bytes(projection),
            "retained runtime pair file or plan integrity mismatch")
    for arm in ("original", "projected"):
        runtime_pair.validate_link(pair / arm, inputs, arm)
    require(pub.digest(pair, "runtime-pair.json") == expected, "retained pair receipt changed")
    return record


def candidate_inventory(native_archive, native_dir):
    require(replay.digest(native_archive) == NATIVE_PRIOR_SHA,
            "native VU1 prior identity differs")
    with zipfile.ZipFile(native_archive) as archive:
        require(archive.testzip() is None, "native VU1 archive CRC failure")
        receipt = json.loads(archive.read("host-pgo-replay.json"))
        require(receipt["schema"] == "ps2-patched-native-vu1-v1" and
                receipt["error"] is None and receipt["observed_equivalence"] is True,
                "native VU1 evidence not accepted")
    folder = native_dir / "native-vu1-inventory"
    inventory = inventory_hashes(folder)
    require(inventory == receipt["candidate_inventory_sha256"],
            "retained native VU1 object inventory differs")
    return folder, inventory


def execute(args, runner, libraries, plan, auth, env, folder, window, speed, *, frame_dump_interval=0, late_end=None):
    folder.mkdir()
    if frame_dump_interval:
        (folder / "frames").mkdir()
        env = dict(env, PS2_FRAME_DUMP=f"{folder / 'frames'}:{frame_dump_interval}")
    command = launch.command_for(runner, args.pair, plan, args.disc_folder,
                                 window, args.max_dispatches, combined=True)
    command[2] = str(libraries[0])
    index = next(i for i, item in enumerate(command) if item.startswith("--patch-vsync-library="))
    command[index] = "--patch-vsync-library=" + str(libraries[1])
    command[command.index("--speed-percent=0")] = f"--speed-percent={speed}"
    command += ["--ee-clock=reference-compat", "--trace",
                f"--report={folder / 'report.json'}",
                f"--gs-webgpu-snapshot={folder / 'gs-webgpu.ppm'}"]
    start = time.monotonic()
    with (folder / "stdout.log").open("wb") as out, (folder / "stderr.log").open("wb") as err:
        completed = subprocess.run(command, env=replay.policy_env(env, host.POLICY),
                                   stdout=out, stderr=err, timeout=args.timeout_seconds, check=False)
    elapsed = time.monotonic() - start
    report = json.loads((folder / "report.json").read_text(encoding="utf-8"))
    stdout = (folder / "stdout.log").read_text(encoding="utf-8", errors="replace")
    stderr = (folder / "stderr.log").read_text(encoding="utf-8", errors="replace")
    require(completed.returncode == 4 and report["snapshot_kind"] == "stopped" and
            report["dispatches"] == args.max_dispatches, "terminal dispatch budget not reached")
    fields = report["gs_fields_started"]
    worker, aot = report["vu1_worker"], report["vu1_aot"]
    require(fields > 0 and report["guest_instruction_attempts"] > 0 and
            worker["enabled"] and worker["collected_jobs"] > 0 and not worker["host_failures"] and
            not worker["rejected_jobs"] and aot["native_pairs"] > 0 and not aot["interpreter_fallbacks"] and
            not report["m2_vif1_producer"]["vu_start_rejections"] and
            not report["timing_observer_failed"] and not report["m2_iop_guest_fault"] and
            "GS async worker failed" not in stderr, "guest or native worker error")
    lines = stdout.splitlines()
    code = [line.split(" at ", 1)[1] for line in lines if line.startswith("EE patch VSync: activated at ")]
    data = [line.split(" at ", 1)[1] for line in lines if line.startswith("EE data patch VSync: activated at ")]
    require(len(code) == 1 and code == data and
            f"EE patch VSync summary: active=1 fields={fields} words={auth['executable_words']}" in lines and
            f"EE data patch VSync summary: fields={fields} writes={auth['writes']}" in lines,
            "combined patch activation or servicing failed")
    require("GS native WebGPU raster readback:" in stdout, "raw GPU snapshot unavailable")
    presentation = report["m2_gs_presentation"]
    if window:
        require(presentation["window_present_succeeded"] > 0, "window never presented")
    interval = env.get("PS2_GS_PRESENT_INTERVAL", "1")
    adaptive = env.get("PS2_GS_ADAPTIVE_PRESENT", "0")
    backoff = env.get("PS2_VU1_BACKGROUND_POLL_BACKOFF", "1")
    if interval != "1" or adaptive != "0":
        require(f"GS host presentation policy: interval={interval} adaptive={adaptive}" in lines,
                "requested presentation policy not observed")
    backoff_counts = None
    if backoff != "1":
        require(f"VU1 background poll backoff limit: {backoff}" in lines,
                "requested backoff not observed")
        matches = re.findall(r"(?m)^VU1 background backoff: suppressed=(\d+) bypassed=(\d+)\r?$", stderr)
        require(len(matches) == 1, "missing background backoff counters")
        backoff_counts = dict(zip(("suppressed", "bypassed"), map(int, matches[0])))
    late = late_execution_window(folder / "stderr.log", late_end or args.max_dispatches, 35000000,
                                 require_presents=window)
    state = normalize(report)
    # Keep raw reports and all diagnostics. Compare guest architecture
    # separately from explicitly varied host observation counters.
    state.pop("vu1_worker")
    state.pop("m2_gs_presentation")
    return {
        "command": command, "returncode": completed.returncode,
        "wall_seconds": elapsed, "fields": fields,
        "instruction_attempts": report["guest_instruction_attempts"],
        "late": late, "worker": worker, "presentation": presentation,
        "backoff_counts": backoff_counts,
        "activation": code[0], "raw_sha256": replay.digest(folder / "gs-webgpu.ppm"),
        "display_sha256": replay.digest(folder / "gs-webgpu-display.ppm"),
        "report_sha256": replay.digest(folder / "report.json"),
        "trace": replay.trace_identity(folder / "stdout.log"),
    }, state


def compare(row, state, control, control_state):
    return {"guest_report_match": state == control_state,
            "trace_match": row["trace"] == control["trace"],
            "raw_image_match": row["raw_sha256"] == control["raw_sha256"],
            "fields_delta": row["fields"] - control["fields"],
            "instruction_attempts_delta": row["instruction_attempts"] - control["instruction_attempts"],
            "activation_match": row["activation"] == control["activation"]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for key in ("pair", "pair-patch-dir", "generation", "data-patch-dir", "disc-folder",
                "memcard", "recording", "evidence", "native-prior", "native-dir", "guest-dir", "out"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--timeout-seconds", type=int, default=900)
    parser.add_argument("--suite", choices=("scheduler", "presentation", "locked", "all", "iop-quantum", "vu1-outline", "spu2-phase", "host-target", "host-fp", "host-opt", "vu1-native-mul", "vu1-native-add", "vu1-native-wide", "vu1-state-capture", "vu1-final-retail", "ee-transfer-feedback", "ee-isolated-replay", "ee-retail-entries", "ee-late-profile", "ee-nested-profile", "ee-late-isolated-replay", "ee-event-yield-replay"), default="all")
    parser.add_argument("--host-pgo", choices=("fresh", "off", "retained"), default="fresh")
    parser.add_argument("--p4-prior", type=Path, help="authenticated P4 archive for iop-quantum")
    parser.add_argument("--p5-prior", type=Path, help="authenticated P5 archive for vu1-outline")
    parser.add_argument("--p6-prior", type=Path, help="authenticated P6a repair archive for spu2-phase")
    parser.add_argument("--p7-prior", type=Path, help="authenticated P7 archive for host-target")
    parser.add_argument("--p8-prior", type=Path, help="authenticated P8 archive for host-fp")
    parser.add_argument("--p9-prior", type=Path, help="P9 profile and build evidence for host-opt")
    parser.add_argument("--p10-prior", type=Path, help="P10 exact runner confirmation for host-opt")
    parser.add_argument("--p11-prior", type=Path, help="authenticated P11 archive for vu1-native-mul")
    parser.add_argument("--p12-prior", type=Path, help="authenticated P12 archive for vu1-native-add")
    parser.add_argument("--p13-prior", type=Path, help="authenticated P13 archive for vu1-native-wide")
    for stage in ("p22", "p24", "p25"):
        parser.add_argument("--" + stage + "-prior", type=Path, help="authenticated " + stage.upper() + " archive")
    parser.add_argument("--p31-prior", type=Path, help="authenticated P31 late isolated capture archive")
    parser.add_argument("--p30-prior", type=Path, help="authenticated P30 hot-owner source archive")
    parser.add_argument("--p28-prior", type=Path, help="authenticated P28 late PC profile archive")
    parser.add_argument("--p21-prior", type=Path, help="authenticated P21 exact transfer archive")
    parser.add_argument("--p20-prior", type=Path, help="authenticated P20 final retail archive")
    parser.add_argument("--p19-prior", type=Path, help="authenticated P19 isolated VU1 archive")
    parser.add_argument("--p14-capture", type=Path, help="authenticated P14 VU1 corpus")
    parser.add_argument("--preflight-only", action="store_true",
                        help="authenticate all retained inputs without building or executing")
    args = parser.parse_args()
    args.max_dispatches = 40000000
    summary = {"schema": "ps2-relaxed-runtime-matrix-v1", "runs": [], "error": None,
               "performance_accepted": False, "functional_review_required": True}
    created = False
    try:
        for key, value in vars(args).items():
            if isinstance(value, Path):
                setattr(args, key, value.resolve(strict=key != "out"))
        require(1 <= args.jobs <= 32 and args.timeout_seconds > 0, "invalid limits")
        require(not Path(str(args.out) + ".zip").exists(), "use a fresh output path")
        require(not any(args.out.is_relative_to(path) or path.is_relative_to(args.out)
                        for path in (args.build_dir, args.pair, args.generation, args.native_dir,
                                     args.guest_dir, args.disc_folder)), "output overlaps retained inputs")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        accepted = optimized.accepted_receipt(args.evidence)
        prior_image = None
        p13 = args.suite == "vu1-native-add"
        p14 = args.suite == "vu1-native-wide"
        capture = args.suite == "vu1-state-capture"
        p20 = args.suite == "vu1-final-retail"
        p32 = args.suite == "ee-event-yield-replay"
        p31 = args.suite == "ee-late-isolated-replay" or p32
        p22 = args.suite == "ee-isolated-replay"
        p26 = args.suite == "ee-retail-entries"
        p29 = args.suite == "ee-nested-profile"
        p28 = args.suite == "ee-late-profile" or p29
        p21 = args.suite == "ee-transfer-feedback" or p22 or p26 or p28 or p31
        p12 = args.suite == "vu1-native-mul" or p13 or p14 or p20
        native_coverage = final_vu1.coverage if p20 else native_mul.coverage
        p6 = args.suite == "vu1-outline" or p12
        candidates = {}
        p7 = args.suite == "spu2-phase"
        p9 = args.suite == "host-fp"
        p11 = args.suite == "host-opt"
        p8 = args.suite == "host-target" or p9 or p11
        require((args.host_pgo == "retained") == (p8 or p28), "retained host PGO requires a supported retained-runner or target experiment")
        if p8:
            if p11:
                require(args.p9_prior is not None and args.p10_prior is not None, "P11 requires P9 and P10 archives")
                p7_data, p7_ref, prior_image, retained_profile = host_opt.read_prior(
                    args.p9_prior, args.p10_prior, args.out / "runner-use")
                summary["p10_prior_sha256"] = host_opt.P10_SHA
                summary["p9_prior_sha256"] = replay.digest(args.p9_prior)
            elif p9:
                require(args.p8_prior is not None, "P9 requires the authenticated P8 archive")
                p7_data, p7_ref, prior_image, retained_profile = target.read_p8(args.p8_prior)
                summary["p8_prior_sha256"] = target.P8_SHA
            else:
                require(args.p7_prior is not None, "P8 requires the authenticated P7 archive")
                p7_data, p7_ref, prior_image, retained_profile = target.read_prior(args.p7_prior)
            require(p7_data["inputs"] == accepted["inputs"] and
                    host.without_runner(p7_data["authentication"]) == host.without_runner(accepted["authentication"]) and
                    p7_data["library_sha256"] == accepted["library_sha256"]["pgo"], "P7 retained workload differs")
            summary["p7_prior_sha256"] = target.P7_SHA
        if p7:
            require(args.p6_prior is not None and args.host_pgo == "fresh", "P7 requires P6a archive and fresh PGO")
            p6_data, p6_ref, prior_image = phase.read_prior(args.p6_prior)
            require(p6_data["inputs"] == accepted["inputs"] and
                    host.without_runner(p6_data["authentication"]) == host.without_runner(accepted["authentication"]) and
                    p6_data["library_sha256"] == accepted["library_sha256"]["pgo"], "P6a retained workload differs")
            summary["p6_prior_sha256"] = phase.P6_SHA
        if p12 or capture:
            require(args.host_pgo == ("off" if capture else "fresh"),
                    "capture requires --host-pgo off; arithmetic experiments require fresh PGO")
            if p14 or capture or p20:
                require(args.p13_prior is not None, "P14 requires authenticated P13 archive")
                p11_data, p11_ref = native_mul.read_p13_prior(args.p13_prior)
                summary["p13_prior_sha256"] = native_mul.P13_SHA
            elif p13:
                require(args.p12_prior is not None, "P13 requires authenticated P12 archive")
                p11_data, p11_ref = native_mul.read_p12_prior(args.p12_prior)
                summary["p12_prior_sha256"] = native_mul.P12_SHA
            else:
                require(args.p11_prior is not None, "P12 requires P11 archive")
                p11_data, p11_ref = native_mul.read_prior(args.p11_prior)
                summary["p11_prior_sha256"] = native_mul.P11_SHA
            require(p11_data["inputs"] == accepted["inputs"] and
                    host.without_runner(p11_data["authentication"]) == host.without_runner(accepted["authentication"]) and
                    p11_data["library_sha256"] == accepted["library_sha256"]["pgo"], "P11 workload differs")
            prior_image = p11_ref["raw_sha256"]
        if p21:
            require(args.host_pgo == ("retained" if p28 else "off") and args.p20_prior is not None,
                    "P21/P28 requires P20 and the appropriate host PGO mode")
            p20_data, p20_ref = ee_feedback.read_prior(args.p20_prior)
            require(p20_data["inputs"] == accepted["inputs"] and
                    host.without_runner(p20_data["authentication"]) ==
                    host.without_runner(accepted["authentication"]) and
                    p20_data["library_sha256"] == accepted["library_sha256"]["pgo"],
                    "P20 workload differs")
            summary["p20_prior_sha256"] = ee_feedback.P20_SHA
            if p22:
                require(args.p21_prior is not None, "P22 requires authenticated P21 feedback")
                p21_data, transfer_rows = ee_targets.audit(args.p20_prior, args.p21_prior)
                summary["p21_prior_sha256"] = ee_targets.P21_SHA
                summary["ee_replay_targets"] = ee_targets.select(transfer_rows)
            if p31:
                require(args.p30_prior is not None, "P31 requires authenticated P30 archive")
                summary["p30_prior_sha256"] = ee_targets.P30_SHA
                summary["ee_replay_targets"] = ee_targets.late_targets(args.p30_prior, p20_data)
                if p32:
                    require(args.p31_prior is not None, "P32 requires authenticated P31 archive")
                    previous_cases = ee_targets.read_p31(args.p31_prior, p20_data)
                    summary["p31_prior_sha256"] = ee_targets.P31_SHA
            if p26:
                require(all(p is not None for p in (args.p22_prior, args.p24_prior, args.p25_prior)),
                        "P26 requires authenticated P22/P24/P25 archives")
                overlay_dir = args.out / "entry-libraries"
                summary["entry_overlay"] = ee_retail.prepare(
                    args.p22_prior, args.p24_prior, args.p25_prior, overlay_dir,
                    p20_data["library_sha256"]["projected"])
        if p20:
            require(args.p19_prior is not None and args.p14_capture is not None and
                    replay.digest(args.p19_prior) == final_vu1.P19_SHA and
                    replay.digest(args.p14_capture) == final_vu1.P14_CAPTURE_SHA,
                    "P20 requires authenticated P19 and P14 archives")
        if p6 and not p12:
            require(args.p5_prior is not None, "VU1 outlining requires --p5-prior")
            p5, prior_image = outline.prior(args.p5_prior)
            require(p5["inputs"] == accepted["inputs"] and
                    host.without_runner(p5["authentication"]) == host.without_runner(accepted["authentication"]) and
                    p5["library_sha256"] == accepted["library_sha256"]["pgo"], "P5 retained workload differs")
            summary["p5_prior_sha256"] = outline.P5_SHA
            summary["p5_control_raw_sha256"] = prior_image
        if args.suite == "iop-quantum":
            require(args.p4_prior is not None, "IOP quantum suite requires --p4-prior")
            p4, prior_image = read_p4(args.p4_prior)
            require(p4["inputs"] == accepted["inputs"] and
                    host.without_runner(p4["authentication"]) ==
                    host.without_runner(accepted["authentication"]) and
                    p4["library_sha256"] == accepted["library_sha256"]["pgo"],
                    "P4 retained workload differs")
            summary["p4_prior_sha256"] = P4_SHA
            summary["p4_control_raw_sha256"] = prior_image
        root = Path(__file__).resolve().parents[1]
        source = host.git_identity(root)
        fixed = {key: replay.digest(getattr(args, key)) for key in ("memcard", "recording")}
        require(fixed == accepted["inputs"] and args.memcard.stat().st_size == 8650752 and
                args.disc_folder.is_dir(), "recording, card or disc path differs")
        libraries = tuple(optimized.verify_file(
            args.guest_dir / ("guest-pgo-" + arm) / "use" / "game-translated.dll",
            accepted["library_sha256"]["pgo"][arm]) for arm in optimized.ARMS)
        native, inventory = candidate_inventory(args.native_prior, args.native_dir)
        if p6 and not p12:
            require(p5["native_inventory"] == inventory, "P5 native inventory differs")
        if p12 or capture:
            require(p11_data["native_inventory"] == inventory, "prior native inventory differs")
        if p7:
            require(p6_data["native_inventory"] == inventory, "P6a native inventory differs")
        if p8:
            require(p7_data["native_inventory"] == inventory, "P7 native inventory differs")
            summary["source_changes_from_p7"] = target.verify_source(root, source, p7_data)
        pad = recording_script(args.recording.read_text(encoding="utf-8", errors="replace"))
        rtc = int(accepted["environment"]["PS2_RTC_FIXED_UTC"])
        env = replay.replay_environment(args.memcard, pad, rtc)
        require(host.comparable_environment(env) == accepted["environment"], "accepted runtime environment differs")
        env.update(PS2_GS_PRESENT_INTERVAL="1", PS2_GS_ADAPTIVE_PRESENT="0",
                   PS2_VU1_BACKGROUND_POLL_BACKOFF="1")
        groups = accepted["authentication"]["groups"]
        validator = lambda pair, elf, patches: validate_retained_pair(
            pair, elf, patches, accepted,
            archived_auth=p20_data["authentication"] if p28 or p31 else None)
        # Validate the complete historical patch pair and data plan before any
        # expensive build. The old host is verified but is never executed.
        retained_runner, retained_libraries = optimized.retained_paths(
            args.native_dir, args.guest_dir, accepted)
        require(retained_libraries == libraries, "retained guest library paths differ")
        plan, old_auth = launch.authenticate(args.elf, args.pair, args.pair_patch_dir,
                                             args.generation, args.data_patch_dir, groups,
                                             retained_runner, True, pair_validator=validator)
        require(old_auth == accepted["authentication"], "retained patch selection differs")
        summary["retained_authentication"] = old_auth
        summary["retained_pair_preflight_passed"] = True
        plan_path = args.out / "data-vsync.txt"
        plan_path.write_bytes(plan)
        print("Retained P6e.4h guest pair and patch plan authenticated", flush=True)
        if p28:
            if p29:
                require(args.p28_prior is not None, "P29 requires authenticated P28 archive")
                p28_counts = ee_late.read_p28(args.p28_prior, p20_data)
                summary["p28_prior_sha256"] = ee_late.P28_SHA
                summary["p28_count_identity"] = p28_counts
            require(inventory == p20_data["native_inventory"] and
                    host.comparable_environment(env) == p20_data["environment"],
                    "P28 retained inventory or environment differs")
            summary.update(source=source, inputs=fixed, native_inventory=inventory,
                           library_sha256=accepted["library_sha256"]["pgo"],
                           host_pgo="retained", host_ipo=p20_data["host_ipo"],
                           environment=host.comparable_environment(env), build_commands={},
                           disc_contents_hashed=False, diagnostic_only=True,
                           decision_p27_sha256=ee_late.P27_SHA,
                           retained_runner_source=p20_data["source"],
                           pair_admission="sha256-pinned-P20-and-P6e4h-retained-binaries")
            if args.preflight_only:
                print("P28 retained workload preflight passed", flush=True)
                return 0
            runner, identity = ee_late.restore_runner(args.p20_prior, p20_data, args.out)
            summary["runners"] = {"retained-exact": identity}
            summary["exact_inventory"] = p20_data["native_shortcut"]["candidates"][final_vu1.EXACT]["inventory_sha256"]
            summary["profile_sha256"] = p20_data["profile_sha256"]

            def authenticate_profile():
                ee_late.verify_runner(runner, identity)
                require(host.git_identity(root) == source and inventory_hashes(native) == inventory and
                        {key: replay.digest(getattr(args, key)) for key in fixed} == fixed and
                        [replay.digest(path) for path in libraries] ==
                        [summary["library_sha256"][arm] for arm in optimized.ARMS] and
                        replay.digest(args.p20_prior) == ee_feedback.P20_SHA,
                        "P28 retained input identity changed")
                current_plan, current = launch.authenticate(
                    args.elf, args.pair, args.pair_patch_dir, args.generation,
                    args.data_patch_dir, groups, runner, True, pair_validator=validator)
                require(current_plan == plan and plan_path.read_bytes() == plan and
                        host.without_runner(current) == host.without_runner(accepted["authentication"]),
                        "P28 patch plan or pair changed")
                return current

            auth = authenticate_profile()
            summary["authentication"] = auth
            with zipfile.ZipFile(args.p20_prior) as previous:
                reference_state = normalize(json.loads(previous.read(p20_ref["folder"] + "/report.json")))
            reference_state.pop("vu1_worker")
            reference_state.pop("m2_gs_presentation")
            metadata_path = args.pair / "projected" / "ee_functions.json"
            require(replay.digest(metadata_path) == auth["projected_metadata_sha256"],
                    "P28 projected owner metadata differs")
            owners = ee_late.owner_index(json.loads(metadata_path.read_text(encoding="utf-8")))
            summary["late_profile_runs"] = []
            profiles = []
            arms = ("profile-1", "profile-2") if p29 else ("control", "profile-1", "profile-2")
            for arm in arms:
                folder = args.out / arm
                flags = {} if arm == "control" else {
                    "PS2_PROFILE_PCS": "1", "PS2_PROFILE_PCS_FIRST": str(ee_late.FIRST),
                    "PS2_PROFILE_PCS_LAST": str(ee_late.LAST)}
                if p29:
                    flags["PS2_RUNTIME_PROFILE"] = "1"
                print("P29 nested EE attribution:" if p29 else "P28 late EE owner attribution:", arm, flush=True)
                row, observed = execute(args, runner, libraries, plan_path, auth,
                                        dict(env, **flags), folder, False, 0)
                row.update(arm=arm, folder=folder.name, flags=flags,
                           target_program=final_vu1.coverage(folder),
                           comparison_to_p20=compare(row, observed, p20_ref, reference_state))
                summary["late_profile_runs"].append(row)
                comparison = row["comparison_to_p20"]
                row["exact"] = (all(comparison[key] for key in
                    ("guest_report_match", "trace_match", "raw_image_match", "activation_match")) and
                    comparison["fields_delta"] == comparison["instruction_attempts_delta"] == 0 and
                    row["display_sha256"] == p20_ref["display_sha256"])
                require(row["exact"] and authenticate_profile() == auth,
                        "P28 profile execution or input identity differs")
                if flags:
                    stdout = (folder / "stdout.log").read_text(encoding="utf-8", errors="replace")
                    require(f"EE PC profile window: first={ee_late.FIRST} last={ee_late.LAST} (native entry ordinal)" in stdout,
                            "P28 requested profile window not observed")
                    profile = ee_late.parse_profile(folder / "report.json.pc-profile.csv",
                        (folder / "stderr.log").read_text(encoding="utf-8", errors="replace"), owners,
                        nested_enabled=p29)
                    if p29:
                        from replay_ee_graphics_profile import check_accounting
                        runtime_profile = json.loads((folder / "report.json").read_text(encoding="utf-8"))["runtime_profile"]
                        require(runtime_profile["enabled"] is True and
                                runtime_profile["schema"] == "ee-runtime-profile-v1" and
                                profile["count_identity"] == p28_counts and
                                replay.digest(args.p28_prior) == ee_late.P28_SHA,
                                "P29 nested profile changed P28 per-entry execution counts")
                        check_accounting(runtime_profile)
                        row["runtime_profile"] = runtime_profile
                    row["profile"] = profile
                    profiles.append(profile)
            summary["ranked_late_owners"] = ee_late.aggregate(profiles)
            if p29:
                summary["ranked_remaining_owners"] = sorted(summary["ranked_late_owners"],
                    key=lambda row: (-row["mean_remaining_ns"], row["owner"], row["module"]))
                print("P29 two exact nested profiles; P28 per-PC counts unchanged", flush=True)
            else:
                print("P28 three exact runs, two complete late PC profiles", flush=True)
            return 0
        config, static = host_configuration(root, args.build_dir, args.out / "host-build")
        require(not any(re.search(r"-f(?:lto|profile-instr)|/LTCG|/GL(?:\s|$)", item)
                        for item in config if item.startswith(("-DCMAKE_C", "-DCMAKE_EXE_LINKER_FLAGS",
                                                               "-DCMAKE_SHARED_LINKER_FLAGS"))),
                "global IPO/PGO flags would contaminate isolated host build")
        config += ["-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF",
                   "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=OFF",
                   "-DEE_HOST_RUNTIME_IPO=ON",
                   "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(native / "vu1-objects.cmake")]
        compiler = Path(next(item.split("=", 1)[1] for item in config
                             if item.startswith("-DCMAKE_CXX_COMPILER="))).resolve(strict=True)
        profdata = compiler.with_name("llvm-profdata.exe" if os.name == "nt" else "llvm-profdata")
        summary.update(source=source, inputs=fixed, native_inventory=inventory,
                       library_sha256=accepted["library_sha256"]["pgo"],
                       host_pgo=args.host_pgo, host_ipo=True, environment=host.comparable_environment(env),
                       build_commands={}, runners={}, disc_contents_hashed=False)
        if p8:
            target.verify_config(config, p7_data)
            with zipfile.ZipFile(args.native_prior) as archive:
                tool_identity = json.loads(archive.read("host-pgo-replay.json"))["tool_sha256"]
            require({"compiler": replay.digest(compiler), "profdata": replay.digest(profdata)} ==
                    tool_identity, "P8 compiler differs from accepted native toolchain")
            summary["tool_sha256"] = tool_identity
        if p12 or capture or p21:
            config = host_opt.config(config, "field-join")
        if p21:
            require(inventory == p20_data["native_inventory"] and
                    summary["environment"] == p20_data["environment"],
                    "P21 retained inventory or environment differs")
        if args.preflight_only:
            print("Preflight passed; no host build or execution requested", flush=True)
            return 0

        if p21:
            exact_dir, exact_hashes = ee_feedback.restore(
                args.p20_prior, p20_data, native, inventory, args.out)
            candidates["control"] = exact_dir, exact_hashes
            summary["p21_exact_inventory"] = exact_hashes
            config = [item for item in config if not item.startswith("-DEE_VU1_AOT_STATIC_MANIFEST=")]
            config.append("-DEE_VU1_AOT_STATIC_MANIFEST=" + str(exact_dir / "vu1-objects.cmake"))

        if p6:
            require(args.host_pgo == "fresh", "VU1 outline requires matched host PGO")
            prepare = final_vu1.prepare if p20 else native_mul.prepare if p12 else outline.prepare
            extra = ({"capture_archive": args.p14_capture, "p19_archive": args.p19_prior} if p20 else
                     {"p13_prior": args.p13_prior} if p14 else {"p12_prior": args.p12_prior} if p13 else {})
            candidates, summary["native_shortcut" if p12 else "native_outline"] = prepare(
                native, inventory, args.native_prior, compiler, profdata, args.out, **extra)

        def logged(command, name):
            with (args.out / (name + ".log")).open("wb") as output:
                subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, check=True)

        def build(label, mode, profile=None, manifest=None, target_arm=None):
            base_config = (host_opt.config(config, target_arm) if p11 else target.build_config(config, target_arm, p9)) if target_arm is not None else config
            command = [*base_config, "-DEE_HOST_RUNTIME_PGO=" + mode,
                       "-DEE_HOST_RUNTIME_PGO_DATA=" + (str(profile) if profile else "")]
            if manifest is not None:
                command = [item for item in command if not item.startswith("-DEE_VU1_AOT_STATIC_MANIFEST=")]
                command.append("-DEE_VU1_AOT_STATIC_MANIFEST=" + str(manifest))
            compile_command = ["cmake", "--build", str(args.out / "host-build"), "--config",
                               "Release", "--target", "ee_game_runner", "--parallel",
                               str(args.jobs), "--verbose"]
            summary["build_commands"][label] = [command, compile_command]
            logged(command, label + "-configure")
            logged(compile_command, label + "-build")
            if p12 and mode == "USE" and manifest is None:
                summary["host_target_compile_evidence"] = host_opt.compile_evidence(
                    (args.out / (label + "-build.log")).read_text(encoding="utf-8", errors="replace"), "field-join")
            if target_arm is not None:
                log = (args.out / (label + "-build.log")).read_text(encoding="utf-8", errors="replace")
                summary.setdefault("host_target_compile_evidence", {})[target_arm] = (
                    host_opt.compile_evidence(log, target_arm) if p11 else target.build_evidence(log, target_arm, p9))
            runner = save_runner(args.out / "host-build", args.out / ("runner-" + label))
            summary["runners"][label] = {"sha256": replay.digest(runner),
                                         "dependencies": host.dependencies(runner)}
            return runner

        def authenticate(runner, label):
            require(host.git_identity(root) == source and inventory_hashes(native) == inventory and
                    {key: replay.digest(getattr(args, key)) for key in fixed} == fixed and
                    [replay.digest(path) for path in libraries] ==
                    [summary["library_sha256"][arm] for arm in optimized.ARMS] and
                    replay.digest(runner) == summary["runners"][label]["sha256"] and
                    host.dependencies(runner) == summary["runners"][label]["dependencies"],
                    "experiment input identity changed")
            if label in candidates:
                candidate_dir, candidate_hashes = candidates[label]
                require(inventory_hashes(candidate_dir) == candidate_hashes, "candidate inventory changed")
            plan, auth = launch.authenticate(args.elf, args.pair, args.pair_patch_dir,
                                             args.generation, args.data_patch_dir, groups, runner, True,
                                             pair_validator=validator)
            require(host.without_runner(auth) == host.without_runner(accepted["authentication"]),
                    "patch pair or data selection differs from accepted evidence")
            if plan_path.exists():
                require(plan_path.read_bytes() == plan, "plan changed")
            else:
                plan_path.write_bytes(plan)
            return auth

        if p8:
            from vu1_clz_experiment import zen2_target_evidence
            probe = args.out / "host-native-target.log"
            with probe.open("wb") as output:
                subprocess.run([str(compiler), "-march=native", "-###", "-x", "c++", "-c", "-"],
                               stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT, check=True)
            summary["host_native_target"] = zen2_target_evidence(probe.read_text(encoding="utf-8"))
            profile = args.out / "host.profdata"
            profile.write_bytes(retained_profile)
            summary["profile_sha256"] = replay.digest(profile)
            require(summary["profile_sha256"] == p7_data["profile_sha256"], "retained P7 profile differs")
            if p11:
                runner = args.out / "runner-use" / "ee_game_runner.exe"
                summary["runners"]["use"] = p7_data["runners"]["zen2-no-fma"]
                summary["retained_control_build"] = p7_data["build_commands"]["zen2-no-fma"]
                summary["host_target_compile_evidence"] = {"field-join": p7_data["host_target_compile_evidence"]["zen2-no-fma"]}
            else:
                runner = build("use", "USE", profile, target_arm="field-join")
            label = "use"
        elif args.host_pgo == "fresh":
            training = build("training", "GENERATE")
            auth = authenticate(training, "training")
            raw = args.out / "host.profraw"
            profile = args.out / "host.profdata"
            print("Training new host profile on accepted deterministic replay", flush=True)
            row, _ = execute(args, training, libraries, plan_path, auth,
                             dict(env, LLVM_PROFILE_FILE=str(raw)), args.out / "training", False, 0)
            summary["training"] = row
            require(authenticate(training, "training") == auth and raw.is_file(), "training evidence differs")
            logged([str(profdata), "merge", "-o", str(profile), str(raw)], "profdata")
            summary["profile_sha256"] = replay.digest(profile)
            runner = build("use", "USE", profile)
            label = "use"
        else:
            runner = build("control", "OFF")
            label = "control"
        auth = authenticate(runner, label)
        summary["authentication"] = auth
        if p26:
            with zipfile.ZipFile(args.p20_prior) as previous:
                prior_state = normalize(json.loads(previous.read(p20_ref["folder"] + "/report.json")))
            prior_state.pop("vu1_worker")
            prior_state.pop("m2_gs_presentation")
            summary["deterministic_runs"] = []
            reference = p20_ref, prior_state
            identities = summary["entry_overlay"]["libraries"]

            def verify_overlays():
                require(all(replay.digest(overlay_dir / arm / "game-translated.dll") ==
                            identity["sha256"] for arm, identity in identities.items()),
                        "P26 candidate library changed")
                require(authenticate(runner, label) == auth, "P26 retained inputs changed")

            def entry_run(arm, folder, window, speed, flags, dump=0):
                verify_overlays()
                row, state = execute(args, runner, libraries, plan_path, auth,
                                     dict(env, **flags, **ee_retail.flags(overlay_dir, arm)),
                                     folder, window, speed, frame_dump_interval=dump,
                                     late_end=39500000)
                row.update(arm=arm, folder=folder.name,
                           target_program=final_vu1.coverage(folder),
                           overlay_coverage=ee_retail.coverage(
                               (folder / "stdout.log").read_text(encoding="utf-8", errors="replace"), arm))
                if arm != "retail":
                    row["overlay_sha256"] = identities[arm]["sha256"]
                if window:
                    require(row["presentation"]["window_present_succeeded"] == row["fields"] and
                            row["presentation"]["skipped_window_fields"] == 0,
                            "P26 requires full presentation")
                verify_overlays()
                return row, state

            for arm in ee_retail.ARMS:
                print("P26 deterministic entry gate:", arm, flush=True)
                row, state = entry_run(arm, args.out / ("deterministic-" + arm),
                                       False, 0, {})
                comparison = compare(row, state, *reference)
                row["comparison_to_p20"] = comparison
                row["exact"] = (all(comparison[k] for k in
                                ("guest_report_match", "trace_match", "raw_image_match", "activation_match")) and
                                comparison["fields_delta"] == comparison["instruction_attempts_delta"] == 0 and
                                row["display_sha256"] == p20_ref["display_sha256"])
                summary["deterministic_runs"].append(row)
                require(row["exact"], "P26 deterministic retail entry gate failed: " + arm)
            control_counts = summary["deterministic_runs"][1]["overlay_coverage"]
            require(summary["deterministic_runs"][2]["overlay_coverage"] == control_counts,
                    "P26 deterministic candidate invocation counts differ")
            relaxed_reference = None
            for repeat, arm in ee_retail.rotated():
                print("P26 presented throughput:", repeat, arm, flush=True)
                flags = phase.flags("field-join", True)
                row, state = entry_run(arm, args.out / f"throughput-{repeat}-{arm}",
                                       True, 0, flags)
                if relaxed_reference is None:
                    relaxed_reference = row, state
                row.update(group="ee-retail-entries", repeat=repeat, flags=flags,
                           comparison=compare(row, state, *relaxed_reference),
                           p20_raw_image_match=row["raw_sha256"] == p20_ref["raw_sha256"])
                summary["runs"].append(row)
            summary["means"] = {arm: {
                "guest_fields_per_second": statistics.mean(
                    row["late"]["guest_fields_per_second"] for row in summary["runs"] if row["arm"] == arm),
                "wall_seconds": statistics.mean(
                    row["wall_seconds"] for row in summary["runs"] if row["arm"] == arm)
            } for arm in ee_retail.ARMS}
            from replay_relaxed_window import audio_evidence, compare_frames, frame_evidence
            summary["functional_runs"] = []
            for suite, speed, dump in (("captures", 0, 120), ("locked-audio", 100, 0)):
                frame_control = None
                for arm in ee_retail.ARMS:
                    flags = dict(phase.flags("field-join", True), PS2_HOST_AUDIO=str(int(speed == 100)))
                    folder = args.out / (suite + "-" + arm)
                    print("P26 functional:", suite, arm, flush=True)
                    row, _ = entry_run(arm, folder, True, speed, flags, dump)
                    row.update(suite=suite, audio=audio_evidence(
                        (folder / "stdout.log").read_text(encoding="utf-8", errors="replace")))
                    if speed == 100:
                        require(row["audio"]["callbacks"] > 0 and row["audio"]["produced"] > 0,
                                "P26 audio device not exercised")
                    if dump:
                        row["frames"] = frame_evidence(folder)
                        if frame_control is None:
                            frame_control = row["frames"]
                        row["frame_comparison"] = compare_frames(frame_control, row["frames"])
                    summary["functional_runs"].append(row)
            return 0
        if p21:
            with zipfile.ZipFile(args.p20_prior) as previous:
                prior_state = normalize(json.loads(previous.read(p20_ref["folder"] + "/report.json")))
            prior_state.pop("vu1_worker")
            prior_state.pop("m2_gs_presentation")
            summary["ee_transfer_runs"] = []
            control_folder = args.out / "feedback-control"
            print("P22 control: exact P20 inventory, replay disabled" if p22 else
                  "P21 control: exact P20 inventory, observer disabled", flush=True)
            control, state = execute(args, runner, libraries, plan_path, auth,
                                     env, control_folder, False, 0)
            control.update(arm="control", folder=control_folder.name,
                           target_program=final_vu1.coverage(control_folder))
            control["comparison_to_p20"] = compare(control, state, p20_ref, prior_state)
            summary["ee_transfer_runs"].append(control)
            require(all(control["comparison_to_p20"][key] for key in
                        ("guest_report_match", "trace_match", "raw_image_match", "activation_match")) and
                    control["comparison_to_p20"]["fields_delta"] == 0 and
                    control["comparison_to_p20"]["instruction_attempts_delta"] == 0 and
                    control["display_sha256"] == p20_ref["display_sha256"],
                    "P21 observer-off control differs from P20 exact reference")
            require(authenticate(runner, label) == auth, "P21/P22 control inputs changed")
            if p22 or p31:
                corpus_path = args.out / "ee-replay-states"
                folder = args.out / "isolated-replay"
                flags = dict(env, PS2_EE_ISOLATED_REPLAY=str(corpus_path))
                if p31:
                    flags["PS2_EE_ISOLATED_REPLAY_LATE"] = "2" if p32 else "1"
                print("P31 late combat isolated replay (diagnostic)" if p31 else
                      "P22 isolated native entry replay and state corpus (diagnostic)", flush=True)
                row, observed = execute(args, runner, libraries, plan_path, auth, flags,
                                        folder, False, 0)
                row.update(arm="isolated-replay", folder=folder.name,
                           target_program=final_vu1.coverage(folder))
                row["comparison"] = compare(row, observed, control, state)
                summary["ee_transfer_runs"].append(row)
                summary["ee_isolated_replay"] = ee_targets.corpus(
                    corpus_path, summary["library_sha256"][optimized.ARMS[1]], late=p31,
                    event_yield=p32)
                if p31:
                    stdout = (folder / "stdout.log").read_text(encoding="utf-8", errors="replace")
                    require("EE isolated replay late window: first=35000000 last=39500000 capacity=32768" in stdout and
                            replay.digest(args.p30_prior) == ee_targets.P30_SHA,
                            "P31 late window or source archive identity differs")
                    if p32:
                        require("EE isolated replay event-yield boundaries: enabled" in stdout and
                                replay.digest(args.p31_prior) == ee_targets.P31_SHA,
                                "P32 event-yield mode or P31 identity differs")
                        summary["p31_invocations_match"] = ee_targets.check_event_corpus(
                            previous_cases, summary["ee_isolated_replay"])
                exact = (all(row["comparison"][key] for key in
                             ("guest_report_match", "trace_match", "raw_image_match", "activation_match")) and
                         row["comparison"]["fields_delta"] == 0 and
                         row["comparison"]["instruction_attempts_delta"] == 0 and
                         row["display_sha256"] == control["display_sha256"])
                summary["ee_isolated_replay"]["capture_exact"] = exact
                require(exact, "P22 live guest state changed during isolated replay")
                require(authenticate(runner, label) == auth, "P22 capture inputs changed")
                if p32:
                    # Qualify the serialised states in a separate process
                    # using the unchanged retail PGO guest library.
                    import shutil
                    from replay_ee_offline import run_fixture
                    command = ["cmake", "--build", str(args.out / "host-build"), "--config",
                               "Release", "--target", "ee_offline_replay", "--parallel", str(args.jobs)]
                    summary["offline_fixture_build"] = command
                    logged(command, "offline-fixture-build")
                    fixture = args.out / "ee_offline_replay.exe"
                    shutil.copy2(args.out / "host-build" / fixture.name, fixture)
                    summary["fixture_sha256"] = replay.digest(fixture)
                    summary["offline_rows"] = []
                    for case in summary["ee_isolated_replay"]["captures"]:
                        name = f"entry-{case['entry']:08x}"
                        result = run_fixture(fixture, libraries[1], corpus_path / name,
                                             case, args.out / ("offline-" + name))
                        summary["offline_rows"].append(result)
                    require(len(summary["offline_rows"]) == 8 and
                            replay.digest(fixture) == summary["fixture_sha256"] and
                            authenticate(runner, label) == auth and
                            replay.digest(args.p31_prior) == ee_targets.P31_SHA,
                            "P32 offline replay or retained inputs differ")
                print("Exact isolated cases:", summary["ee_isolated_replay"]["exact"],
                      "callback-dependent:", summary["ee_isolated_replay"]["callback_dependent"],
                      flush=True)
                return 0
            folder = args.out / "feedback-sampled"
            feedback_path = args.out / "ee-transfer-feedback.csv"
            flags = dict(env, PS2_EE_TRANSFER_FEEDBACK=str(feedback_path),
                         PS2_EE_TRANSFER_FEEDBACK_WINDOW=f"{ee_feedback.FIRST},{ee_feedback.LAST}",
                         PS2_EE_TRANSFER_FEEDBACK_STRIDE=str(ee_feedback.STRIDE))
            print("P21 sampled transfer feedback (diagnostic, not throughput)", flush=True)
            row, observed = execute(args, runner, libraries, plan_path, auth, flags,
                                    folder, False, 0)
            row.update(arm="sampled", folder=folder.name,
                       target_program=final_vu1.coverage(folder))
            row["comparison"] = compare(row, observed, control, state)
            summary["ee_transfer_runs"].append(row)
            summary["ee_transfer_feedback"] = ee_feedback.parse_feedback(feedback_path)
            summary["ee_transfer_feedback"]["libraries"] = {
                "1": summary["library_sha256"][optimized.ARMS[0]],
                "2": summary["library_sha256"][optimized.ARMS[1]]}
            summary["ee_transfer_feedback"]["capture_exact"] = (
                all(row["comparison"][key] for key in
                    ("guest_report_match", "trace_match", "raw_image_match", "activation_match")) and
                row["comparison"]["fields_delta"] == 0 and
                row["comparison"]["instruction_attempts_delta"] == 0 and
                row["display_sha256"] == control["display_sha256"])
            require(authenticate(runner, label) == auth, "P21 capture inputs changed")
            print("P21 transfer observations:", summary["ee_transfer_feedback"]["classified"],
                  "exact capture:", summary["ee_transfer_feedback"]["capture_exact"], flush=True)
            return 0
        if capture:
            from vu1_isolated_replay import capture_manifest
            capture_dir = args.out / "vu1-states"
            capture_flags = phase.flags("field-join", True)
            capture_flags["PS2_VU1_REPLAY_CAPTURE"] = str(capture_dir)
            print("Capturing accurate native VU1 launch states (not a throughput test)", flush=True)
            row, _ = execute(args, runner, libraries, plan_path, auth, dict(env, **capture_flags),
                             args.out / "capture-run", True, 0, late_end=39500000)
            summary["capture_run"] = row
            require(row["presentation"]["window_present_succeeded"] == row["fields"] and
                    row["presentation"]["skipped_window_fields"] == 0, "capture presentation incomplete")
            require(authenticate(runner, label) == auth, "capture inputs changed")
            summary["vu1_state_capture"] = capture_manifest(
                args.out, native, inventory, source, capture_flags)
            print("Captured", len(summary["vu1_state_capture"]["records"]), "unique VU1 states", flush=True)
            return 0
        controls = {}
        runners = {"field-join": (runner, label)}
        eligible = []
        if p6:
            from vu1_register_pilot import cmake_cache
            def host_objects():
                return {p.relative_to(args.out / "host-build").as_posix(): replay.digest(p)
                        for p in (args.out / "host-build").rglob("*.obj") if p.is_file()}
            host_before = host_objects()
            require(bool(host_before), "missing host object evidence")
            summary["host_object_sha256"] = host_before
            for arm, (folder, hashes) in candidates.items():
                manifest = folder / "vu1-objects.cmake"
                changed = build(arm, "USE", profile, manifest)
                cache = cmake_cache(args.out / "host-build" / "CMakeCache.txt")
                require(host_objects() == host_before and replay.digest(profile) == summary["profile_sha256"] and
                        cache["EE_HOST_RUNTIME_PGO"][1] == "USE" and
                        Path(cache["EE_HOST_RUNTIME_PGO_DATA"][1]).resolve() == profile and
                        Path(cache["EE_VU1_AOT_STATIC_MANIFEST"][1]).resolve() == manifest and
                        summary["runners"][arm]["dependencies"] == summary["runners"][label]["dependencies"] and
                        summary["runners"][arm]["sha256"] != summary["runners"][label]["sha256"],
                        "native candidate relink changed host inputs or failed to change executable")
                runners[arm] = (changed, arm)
            require(len({summary["runners"][tag]["sha256"] for _, tag in runners.values()}) == len(runners),
                    "candidate runners are not distinct")
            summary["deterministic_runs"] = []
            reference = None
            for arm, (binary, tag) in runners.items():
                current = authenticate(binary, tag)
                folder = args.out / ("deterministic-" + arm)
                print("P20 execution gate:" if p20 else "P14 execution gate:" if p14 else "P13 execution gate:" if p13 else "P12 execution gate:" if p12 else "P6 deterministic gate:", arm, flush=True)
                row, state = execute(args, binary, libraries, plan_path, current, env, folder, False, 0,
                                     late_end=39500000)
                row.update(arm=arm, folder=folder.name, runner_sha256=current["runner_sha256"])
                if reference is None:
                    if p12:
                        require(all(row[k] == p11_ref[k] for k in (
                            "trace", "raw_sha256", "display_sha256", "fields", "instruction_attempts", "activation")),
                            "P12 accurate deterministic control differs from P11")
                    reference = row, state
                if p12:
                    row["target_program"] = native_coverage(folder)
                row["comparison"] = compare(row, state, *reference)
                c = row["comparison"]
                row["exact"] = (c["guest_report_match"] and c["trace_match"] and c["raw_image_match"] and
                                c["fields_delta"] == 0 and c["instruction_attempts_delta"] == 0 and
                                c["activation_match"] and row["display_sha256"] == reference[0]["display_sha256"])
                summary["deterministic_runs"].append(row)
                require(authenticate(binary, tag) == current, "deterministic inputs changed")
                if p20 and arm == final_vu1.EXACT:
                    require(row["exact"], "P20 exact candidate failed deterministic parity")
                if arm != "field-join" and (row["exact"] or (p12 and (not p20 or arm == final_vu1.APPROX))):
                    eligible.append(arm)
            require(bool(eligible), "all native candidates failed execution gate")
            summary["eligible_arms"] = eligible
        if p8:
            require(summary["runners"][label]["dependencies"] == p7_data["runners"]["use"]["dependencies"],
                    "P8 control dependencies differ from P7")
            for arm in (host_opt.ARMS if p11 else target.P9_ARMS if p9 else target.ARMS):
                if arm != "field-join":
                    binary = build(arm, "USE", profile, target_arm=arm)
                    require(summary["runners"][arm]["dependencies"] == summary["runners"][label]["dependencies"] and
                            replay.digest(profile) == summary["profile_sha256"], "P8 dependency or profile changed")
                    runners[arm] = (binary, arm)
            require(len({summary["runners"][tag]["sha256"] for _, tag in runners.values()}) == len(runners),
                    "P8 runner identities are not distinct")
            summary["deterministic_runs"] = []
            reference = None
            for arm, (binary, tag) in runners.items():
                current = authenticate(binary, tag)
                folder = args.out / ("deterministic-" + arm)
                print("P11 deterministic gate:" if p11 else "P9 deterministic gate:" if p9 else "P8 deterministic gate:", arm, flush=True)
                flags = phase.flags("field-join", False)
                row, state = execute(args, binary, libraries, plan_path, current, dict(env, **flags),
                                     folder, False, 0, late_end=39500000)
                row.update(arm=arm, folder=folder.name, flags=flags, runner_sha256=current["runner_sha256"],
                           clock_coverage=phase.coverage(
                               (folder / "stdout.log").read_text(encoding="utf-8", errors="replace"), "field-join"))
                if reference is None:
                    require(all(row[k] == p7_ref[k] for k in (
                        "trace", "raw_sha256", "display_sha256", "fields", "instruction_attempts", "activation")),
                        "P8 deterministic control differs from P7")
                    reference = row, state
                c = compare(row, state, *reference)
                row["comparison"] = c
                row["exact"] = (c["guest_report_match"] and c["trace_match"] and c["raw_image_match"] and
                                c["fields_delta"] == 0 and c["instruction_attempts_delta"] == 0 and
                                c["activation_match"] and row["display_sha256"] == reference[0]["display_sha256"])
                summary["deterministic_runs"].append(row)
                require(authenticate(binary, tag) == current, "P8 deterministic inputs changed")
                if p9 and arm == "host-zen2":
                    previous = next(r for r in p7_data["deterministic_runs"] if r["arm"] == arm)
                    row["p8_failed_image_reproduced"] = (row["raw_sha256"] == previous["raw_sha256"] and
                                                          row["display_sha256"] == previous["display_sha256"])
                if arm != "field-join" and row["exact"] and not (p9 and arm == "host-zen2"):
                    eligible.append(arm)
            require(bool(eligible) or p9 or p11, "all host candidates failed deterministic gate")
            summary["eligible_arms"] = eligible
        if p7:
            summary["deterministic_runs"] = []
            reference = None
            for arm in phase.ARMS:
                folder = args.out / ("deterministic-" + arm)
                print("P7 deterministic gate:", arm, flush=True)
                flags = phase.flags(arm, False)
                row, state = execute(args, runner, libraries, plan_path, auth, dict(env, **flags),
                                     folder, False, 0, late_end=39500000)
                row.update(arm=arm, folder=folder.name, flags=flags, runner_sha256=auth["runner_sha256"])
                row["clock_coverage"] = phase.coverage(
                    (folder / "stdout.log").read_text(encoding="utf-8", errors="replace"), arm)
                if reference is None:
                    require(all(row[k] == p6_ref[k] for k in (
                        "trace", "raw_sha256", "display_sha256", "fields", "instruction_attempts", "activation")),
                        "P7 deterministic control differs from P6a")
                    reference = row, state
                c = compare(row, state, *reference)
                row["comparison"] = c
                row["exact"] = (c["guest_report_match"] and c["trace_match"] and c["raw_image_match"] and
                                c["fields_delta"] == 0 and c["instruction_attempts_delta"] == 0 and
                                c["activation_match"] and row["display_sha256"] == reference[0]["display_sha256"])
                summary["deterministic_runs"].append(row)
                require(authenticate(runner, label) == auth, "P7 deterministic inputs changed")
                if arm != "field-join" and row["exact"]:
                    eligible.append(arm)
            require(bool(eligible), "all P7 candidates failed deterministic gate")
            summary["eligible_arms"] = eligible
        cases = (final_vu1.matrix(eligible) if p20 else native_mul.matrix(eligible, p13, p14) if p12 else host_opt.matrix(eligible) if p11 else target.matrix(eligible, p9) if p8 else phase.matrix(eligible) if p7 else outline.matrix(eligible) if p6 else
                 p5_matrix() if args.suite == "iop-quantum" else matrix())
        for group, repeat, name, window, speed, flags in cases:
            if args.suite not in ("all", group):
                continue
            folder = args.out / f"{group}-{repeat}-{name}"
            print("Relaxed runtime:", folder.name, flush=True)
            active_runner, active_label = runners[name] if p6 or p8 else (runner, label)
            active_auth = authenticate(active_runner, active_label) if p6 or p8 else auth
            row, state = execute(args, active_runner, libraries, plan_path, active_auth, dict(env, **flags),
                                 folder, window, speed, late_end=39500000 if p6 or p7 or p8 else None)
            if p6:
                row.update(runner_sha256=active_auth["runner_sha256"])
                row["p13_raw_image_match" if p14 or p20 else "p12_raw_image_match" if p13 else "p11_raw_image_match" if p12 else "p5_raw_image_match"] = row["raw_sha256"] == prior_image
                if p12:
                    row["target_program"] = native_coverage(folder)
                require(row["presentation"]["window_present_succeeded"] == row["fields"] and
                        row["presentation"]["skipped_window_fields"] == 0, "P6 requires full presentation")
            if p7:
                row.update(runner_sha256=active_auth["runner_sha256"],
                           p6_raw_image_match=row["raw_sha256"] == prior_image,
                           clock_coverage=phase.coverage(
                               (folder / "stdout.log").read_text(encoding="utf-8", errors="replace"), name))
                require(row["presentation"]["window_present_succeeded"] == row["fields"] and
                        row["presentation"]["skipped_window_fields"] == 0, "P7 requires full presentation")
            if p8:
                row.update(runner_sha256=active_auth["runner_sha256"],
                           p7_raw_image_match=row["raw_sha256"] == prior_image,
                           clock_coverage=phase.coverage(
                               (folder / "stdout.log").read_text(encoding="utf-8", errors="replace"), "field-join"))
                require(row["presentation"]["window_present_succeeded"] == row["fields"] and
                        row["presentation"]["skipped_window_fields"] == 0, "P8 requires full presentation")
            row.update(group=group, repeat=repeat, arm=name, flags=flags,
                       folder=folder.name, speed_percent=speed)
            if group not in controls:
                controls[group] = (row, state)
            control, control_state = controls[group]
            row["comparison"] = compare(row, state, control, control_state)
            if args.suite == "iop-quantum":
                row["p4_raw_image_match"] = row["raw_sha256"] == prior_image
                quantum = int(flags.get("PS2_IOP_IDLE_SERVICE_QUANTUM", "1"))
                if quantum > 1:
                    row["iop_quantum"] = iop_quantum_evidence(
                        (folder / "stdout.log").read_text(encoding="utf-8", errors="replace"),
                        quantum)
            summary["runs"].append(row)
            require(authenticate(active_runner, active_label) == active_auth, "authentication changed after execution")
            # Continue after evidence differences; they are the experiment.
            # Hard runtime failures stop the matrix rather than claim speed.
        if p6 or p7 or p8:
            # Profile separately; do not include attribution runs in throughput means.
            summary["attribution_runs"] = []
            for arm in ["field-join", *eligible]:
                binary, tag = (runner, label) if p7 else runners[arm]
                current = authenticate(binary, tag)
                folder = args.out / ("attribution-" + arm)
                flags = dict(next(outline.matrix([]))[-1], PS2_RUNTIME_PROFILE="1",
                             PS2_PROFILE_IOP_SERVICE="1", PS2_PROFILE_EE_PHASES="1",
                             PS2_VU1_WORKER_PROFILE="1", PS2_VU1_NATIVE_OVERLAP_PROFILE="1",
                             PS2_VU1_WORKER_PROFILE_WINDOW="35000000,39500000")
                if p7:
                    flags.update(phase.flags(arm, True), PS2_PROFILE_IOP_KERNEL="1")
                if p8:
                    flags.update(phase.flags("field-join", True), PS2_PROFILE_IOP_KERNEL="1")
                print("P20 attribution:" if p20 else "P14 attribution:" if p14 else "P13 attribution:" if p13 else "P12 attribution:" if p12 else "P11 attribution:" if p11 else "P9 attribution:" if p9 else "P8 attribution:" if p8 else "P7 attribution:" if p7 else "P6 attribution:", arm, flush=True)
                row, _ = execute(args, binary, libraries, plan_path, current, dict(env, **flags),
                                 folder, True, 0, late_end=39500000)
                row.update(arm=arm, folder=folder.name, runner_sha256=current["runner_sha256"])
                if p7:
                    row["clock_coverage"] = phase.coverage(
                        (folder / "stdout.log").read_text(encoding="utf-8", errors="replace"), arm)
                if p8:
                    row["clock_coverage"] = phase.coverage(
                        (folder / "stdout.log").read_text(encoding="utf-8", errors="replace"), "field-join")
                if p12:
                    row["target_program"] = native_coverage(folder)
                if p14:
                    indices = summary["native_shortcut"]["candidates"][native_mul.WIDE_ARM]["changed_indices"]
                    row["wide_programs"] = native_mul.wide_coverage(folder, indices)
                summary["attribution_runs"].append(row)
                require(authenticate(binary, tag) == current, "attribution inputs changed")
            require(replay.digest(profile) == summary["profile_sha256"], "host profile changed")
        if p12:
            from replay_relaxed_window import audio_evidence, compare_frames, frame_evidence
            summary["functional_runs"] = []
            for suite, speed, dump in (("captures", 0, 120), ("locked-audio", 100, 0)):
                frame_control = None
                for arm, (binary, tag) in runners.items():
                    current = authenticate(binary, tag)
                    folder = args.out / (suite + "-" + arm)
                    flags = phase.flags("field-join", True)
                    flags["PS2_HOST_AUDIO"] = str(int(speed == 100))
                    row, _ = execute(args, binary, libraries, plan_path, current, dict(env, **flags),
                                     folder, True, speed, frame_dump_interval=dump, late_end=39500000)
                    row.update(arm=arm, suite=suite, folder=folder.name, runner_sha256=current["runner_sha256"],
                               target_program=native_coverage(folder),
                               audio=audio_evidence((folder / "stdout.log").read_text(encoding="utf-8", errors="replace")))
                    require(row["presentation"]["window_present_succeeded"] == row["fields"] and
                            row["presentation"]["skipped_window_fields"] == 0, "P12 full presentation failed")
                    if speed == 100:
                        require(row["audio"]["callbacks"] > 0 and row["audio"]["produced"] > 0,
                                "P12 audio device not exercised")
                    if p14 and arm == native_mul.WIDE_ARM:
                        indices = summary["native_shortcut"]["candidates"][arm]["changed_indices"]
                        row["wide_programs"] = native_mul.wide_coverage(folder, indices)
                    if dump:
                        row["frames"] = frame_evidence(folder)
                        if frame_control is None:
                            frame_control = row["frames"]
                        row["frame_comparison"] = compare_frames(frame_control, row["frames"])
                    summary["functional_runs"].append(row)
                    require(authenticate(binary, tag) == current, "P12 functional inputs changed")
        summary["means"] = {
            group + "/" + name: {
                "guest_fields_per_second": statistics.mean(r["late"]["guest_fields_per_second"] for r in rows),
                "wall_seconds": statistics.mean(r["wall_seconds"] for r in rows),
                "successful_presents": [r["presentation"]["window_present_succeeded"] for r in rows],
            }
            for group, name in sorted({(r["group"], r["arm"]) for r in summary["runs"]})
            if (rows := [r for r in summary["runs"] if r["group"] == group and r["arm"] == name])
        }
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        summary["error"] = str(error)
        print("Relaxed runtime matrix stopped:", error, file=sys.stderr)
    finally:
        if created:
            receipt = args.out / "relaxed-runtime.json"
            receipt.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
            with zipfile.ZipFile(str(args.out) + ".zip", "x", zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file() and not path.is_relative_to(args.out / "host-build"):
                        relative = path.relative_to(args.out)
                        if relative.parts[0].startswith("inventory-"):
                            retained = {("program_52.obj",), ("ir", "program_52.ll")}
                            if args.suite == "vu1-native-wide" and relative.parts[0] == "inventory-native-mul-wide":
                                # Keep every targeted candidate IR/object, even after a stopped build.
                                for index in native_mul.WIDE_INDICES:
                                    retained.update({(f"program_{index}.obj",), ("ir", f"program_{index}.ll")})
                            if args.suite in ("vu1-final-retail", "ee-transfer-feedback", "ee-isolated-replay", "ee-retail-entries", "ee-late-isolated-replay", "ee-event-yield-replay"):
                                for index in final_vu1.COUNTS:
                                    retained.update({(f"program_{index}.obj",), ("ir", f"program_{index}.ll")})
                            if relative.parts[1:] not in retained:
                                continue
                        archive.write(path, relative)
            print("Replay archive:", str(args.out) + ".zip", flush=True)
    return 1 if summary["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
