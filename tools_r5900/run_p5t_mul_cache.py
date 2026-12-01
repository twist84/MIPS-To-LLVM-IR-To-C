#!/usr/bin/env python3
"""P5t: independently replay exact LLVM multiply caches and first-service join controls."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

from replay_ee_dedup_experiment import (
    late_execution_window, read_json, record_count, replay_environment, replay_summary,
    run_one, sha, terminal_budget, trace_comparison, validate_raster_library,
)
from run_p5r_memo_shadow import architectural_report, trace_identity
from vu1_register_pilot import host_configuration, receipt, save_runner
from vu1_mul_cache import build_inventory, MODES, P5U_MODES, SCALAR_COUNTERS, TRANSPORT_FIELDS
from vu1_site_analysis import SITE_COUNTERS


def differing_fields(left, right, prefix=""):
    if isinstance(left, dict) and isinstance(right, dict):
        rows = {}
        for key in sorted(left.keys() | right.keys()):
            path = prefix + "." + key if prefix else key
            if key not in left or key not in right:
                rows[path] = [left.get(key), right.get(key)]
            else:
                rows.update(differing_fields(left[key], right[key], path))
        return rows
    if isinstance(left, list) and isinstance(right, list) and len(left) == len(right):
        rows = {}
        for i, (a, b) in enumerate(zip(left, right)):
            rows.update(differing_fields(a, b, f"{prefix}[{i}]"))
        return rows
    return {prefix: [left, right]} if left != right else {}


def validate_probe(report, mode, targets):
    rows = {}
    for program in report["vu1_aot"]["program_profiles"]:
        identity = (program["pc"], program["code_fnv1a64"])
        if "memo_shadow" in program:
            raise ValueError("unexpected whole-invocation shadow profiler")
        if "vu_mul_profile" not in program:
            continue
        if mode not in ("scalar-reuse", "site-reuse") or identity not in targets or identity in rows:
            raise ValueError("unexpected/duplicate IR probe export")
        raw = program["vu_mul_profile"]
        if set(raw) != set(TRANSPORT_FIELDS):
            raise ValueError("unrecognized diagnostic transport")
        values = [raw[field] for field in TRANSPORT_FIELDS]
        if any(type(value) is not int or value < 0 for value in values):
            raise ValueError("invalid/empty IR probe counts")
        if not 0 <= values[1] <= values[2] <= values[0]:
            raise ValueError("inconsistent exact scalar operand reuse counts")
        rows[identity] = {"pc": identity[0], "code_fnv1a64": identity[1],
                          "native_runs": program["native_runs"],
                          "compiled_exclusive_ns": program["compiled_exclusive_ns"],
                          **dict(zip(SITE_COUNTERS if mode == "site-reuse" else SCALAR_COUNTERS, values))}
    if mode in ("scalar-reuse", "site-reuse") and set(rows) != targets:
        raise ValueError("missing exact probe targets")
    normalized = architectural_report(report)
    # Only this receipt-authenticated mode may remove these host-only counters.
    for program in normalized["vu1_aot"]["program_profiles"]:
        program.pop("vu_mul_profile", None)
    return normalized, list(rows.values())


def check_run(folder, row, polls, limit, vu_async, mode, targets):
    pad = replay_summary(folder / "stderr.log")
    if (row["returncode"] != 4 or not terminal_budget(folder, limit) or
            pad != {"consumed": polls, "total": polls, "valid": True}):
        raise ValueError("strict terminal/PAD gate failed: " + str(folder) + " " + str(pad))
    report = read_json(folder / "report.json")
    worker, aot = report["vu1_worker"], report["vu1_aot"]
    if (not aot["native_pairs"] or aot["interpreter_fallbacks"] or
            worker["enabled"] is not vu_async or (vu_async and not worker["collected_jobs"]) or
            worker["host_failures"] or report["timing_observer_failed"] or report["m2_iop_guest_fault"]):
        raise ValueError("native/timing gate failed: " + str(folder))
    normalized, counts = validate_probe(report, mode, targets)
    row.update(pad=pad, probes=counts, trace=trace_identity(folder / "stdout.log"),
               image_sha256=sha(folder / "gs-webgpu.ppm"),
               report_digest=hashlib.sha256(json.dumps(normalized,
                   sort_keys=True, separators=(",", ":")).encode()).hexdigest(),
               late=late_execution_window(folder / "stderr.log", limit, require_presents=True))
    return normalized


# Only host diagnostic fields are excluded for the P5u policy comparison.
# Guest-visible pending state, job counts, errors and attempted pairs remain.
P5U_HOST_WORKER_FIELDS = (
    "native_overlap_profile", "compiled_attempted_pairs",
    "controller_wait_calls", "controller_poll_calls", "controller_empty_polls",
    "ee_native_overlap_intervals", "ee_native_pending_boundaries",
    "ee_native_completed_at_entry", "ee_native_completed_at_exit",
)
P5U_REFERENCE_IMAGE = "79318e59dacd3080625ba1d5d7c5ab570970a1a9f8a05a59366ad4b75931edfe"
P5U_REFERENCE_TRACE = "231413891a54256aa7a81f4d09617a23c5baa93c559e303ce2fd871e19f13daf"


def run_group(a, library, runners, env, name, recording, vu_async, gs_async, join=False,
              *, p5u=False, observation=False, candidate_observation=False, attribution=False):
    directory = a.out / name
    directory.mkdir()
    phase = {"runs": {}, "error": None, "admitted": False,
             "vu1_async": vu_async, "gs_async": gs_async, "deterministic_join": join,
             "recording_sha256": sha(recording), "observation_join": observation,
             "candidate_observation": candidate_observation, "attribution": attribution}
    args = argparse.Namespace(elf=a.elf, disc=a.disc, max_dispatches=a.max_dispatches,
                              timeout_seconds=600)
    env = dict(env, PS2_VU1_ASYNC=str(int(vu_async)), PS2_GS_ASYNC=str(int(gs_async)),
               PS2_PAD0_REPLAY=str(recording), PS2_VU1_WORKER_PROFILE=str(int(vu_async)),
               PS2_VU1_DETERMINISTIC_JOIN=str(int(join)))
    if p5u:
        env.update(PS2_VU1_WORKER_PROFILE=str(int(attribution)),
                   PS2_VU1_NATIVE_OVERLAP_PROFILE=str(int(attribution)))
    try:
        polls = record_count(recording)
        reference = None
        for arm, runner, mode in runners:
            print(f"P5t {name}: {arm}", flush=True)
            folder = directory / arm
            args.runner = runner
            arm_observation = observation or (candidate_observation and arm == "candidate")
            arm_join = join and not arm_observation
            arm_env = dict(env, PS2_VU1_DETERMINISTIC_JOIN=str(int(arm_join)),
                           PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN=str(int(arm_observation)))
            row = run_one(args, library, folder, arm_env)
            phase["runs"][arm] = row
            try:
                normalized = check_run(folder, row, polls, a.max_dispatches, vu_async, mode, a.targets)
                if p5u:
                    raw_report = read_json(folder / "report.json")
                    row["worker"] = raw_report["vu1_worker"]
                    row["strict_report_digest"] = row["report_digest"]
                    row["reference_image_trace_match"] = (
                        row["image_sha256"] == P5U_REFERENCE_IMAGE and
                        row["trace"]["sha256"] == P5U_REFERENCE_TRACE)
                    if not vu_async and not row["reference_image_trace_match"]:
                        raise ValueError("synchronous run differs from authenticated P5t image/trace")
                    if vu_async:
                        for field in P5U_HOST_WORKER_FIELDS:
                            normalized["vu1_worker"].pop(field)
                        row["report_digest"] = hashlib.sha256(json.dumps(
                            normalized, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
                if vu_async:
                    stdout = (folder / "stdout.log").read_bytes().splitlines()
                    marker = f"VU1 deterministic first-service join: {int(arm_join)}".encode()
                    if marker not in stdout:
                        raise ValueError("missing VU1 publication policy marker")
                    if p5u and f"VU1 deterministic observation join: {int(arm_observation)}".encode() not in stdout:
                        raise ValueError("missing VU1 observation policy marker")
                if reference is None:
                    reference = normalized
                else:
                    base = phase["runs"]["baseline"]
                    trace = trace_comparison(directory / "baseline" / "stdout.log", folder / "stdout.log")
                    row["trace_comparison"] = trace
                    row["report_differences"] = differing_fields(reference, normalized)
                    if (not trace["common_samples"] or trace["different_common_samples"] or
                            trace["unpaired_samples"] or any(row[k] != base[k] for k in
                            ("image_sha256", "trace", "report_digest", "pad"))):
                        raise ValueError("strict A/A or probe comparison failed: " + arm)
                row["admitted"] = True
            except (OSError, ValueError, KeyError) as error:
                row["error"] = str(error)
                row["admitted"] = False
                # Independent probes can still be measured after another probe
                # fails, but never run candidates after a failed A/A control.
                if arm in ("baseline", "control"):
                    raise
        if sha(recording) != phase["recording_sha256"]:
            raise ValueError("PAD input changed")
        phase["admitted"] = all(row["admitted"] for row in phase["runs"].values())
        if len(runners) == 3 and phase["admitted"]:
            aa, ab, b = (phase["runs"][arm] for arm, _, _ in runners)
            mean = (aa["wall_seconds"] + ab["wall_seconds"]) / 2
            phase["wall_comparison"] = {"aa_percent": abs(aa["wall_seconds"] - ab["wall_seconds"]) / mean * 100,
                                        "gain_percent": (mean - b["wall_seconds"]) / mean * 100}
            phase["late_comparison"] = {}
            for metric in ("guest_fields_per_second", "presents_per_second", "dispatches_per_second"):
                x, y, z = (row["late"][metric] for row in (aa, ab, b))
                mean = (x + y) / 2
                if mean > 0:
                    phase["late_comparison"][metric] = {"aa_percent": abs(x-y) / mean * 100,
                                                        "gain_percent": (z-mean) / mean * 100}
    except (OSError, ValueError, KeyError) as error:
        phase["error"] = str(error)
    return phase


def main(p5u=False):
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("profile", "elf", "disc", "recording", "out"):
        p.add_argument("--" + key, required=True, type=Path)
    p.add_argument("--build-dir", type=Path, default=Path("build"))
    p.add_argument("--async-recording", type=Path)
    p.add_argument("--sync-only", action="store_true")
    p.add_argument("--repeats", type=int, choices=(2, 3), default=2)
    modes = P5U_MODES if p5u else MODES
    p.add_argument("--modes", nargs="+", choices=modes, default=list(modes))
    if p5u:
        p.add_argument("--scalar-target", default="0620:a915d89f3ba0632f")
    p.add_argument("--both-async", action="store_true", help="also test first-service join with GS async enabled")
    p.add_argument("--targets", nargs=2, default=("0730:80e18246ed4922d9", "0620:a915d89f3ba0632f"))
    p.add_argument("--jobs", type=int, default=8)
    p.add_argument("--max-dispatches", type=int, default=40000000)
    p.add_argument("--site", action="append", default=[], metavar="ENTRY:HASH:PC:ORDINAL")
    a = p.parse_args()
    for key, value in vars(a).items():
        if isinstance(value, Path):
            setattr(a, key, value.resolve())
    if p5u and a.max_dispatches != 40000000:
        p.error("P5u requires the authenticated 40M dispatch reference")
    if (os.name != "nt" or not 1 <= a.jobs <= 16 or
            not 27500000 < a.max_dispatches <= 0xffffffff):
        p.error("Windows native O5, 1–16 jobs and a complete late dispatch window required")
    if a.out.exists() or a.out.with_suffix(".zip").exists() or any(
            a.out.is_relative_to(path) or path.is_relative_to(a.out)
            for path in (a.profile, a.disc, a.build_dir, a.recording, a.elf, a.async_recording) if path is not None):
        p.error("fresh isolated output required")
    if (any(not re.fullmatch(r"[0-9a-fA-F]{4}:[0-9a-fA-F]{16}", target) for target in a.targets) or
            len(set(target.lower() for target in a.targets)) != 2):
        p.error("two distinct PC:code identity pairs required")
    a.targets = {(int(target[:4], 16), target[5:].lower()) for target in a.targets}
    selectors = {}
    for item in a.site:
        m = re.fullmatch(r"([0-9a-fA-F]{4}):([0-9a-fA-F]{16}):([0-9a-fA-F]{4}):(\d+)", item)
        if not p5u or not m:
            p.error("invalid P5u site selector")
        identity = (int(m[1], 16), m[2].lower())
        if identity not in a.targets or identity in selectors:
            p.error("unknown or duplicate site target")
        selectors[identity] = (int(m[3], 16), int(m[4]))
    if any(pc >= 0x4000 or pc & 7 for pc, _ in a.targets):
        p.error("unaligned or out-of-range PC")
    if p5u:
        if a.async_recording and sha(a.async_recording) != sha(a.recording):
            p.error("P5u requires the same authenticated PAD recording for all policies")
        if not re.fullmatch(r"[0-9a-fA-F]{4}:[0-9a-fA-F]{16}", a.scalar_target):
            p.error("invalid scalar target identity")
        scalar_target = (int(a.scalar_target[:4], 16), a.scalar_target[5:].lower())
        if scalar_target not in a.targets:
            p.error("scalar target must be one of the authenticated program identities")
    root = Path(__file__).resolve().parents[1]
    a.out.mkdir(parents=True)
    summary = {"schema": "ee-p5u-batch-v1" if p5u else "ee-p5t-mul-cache-v1", "production_promotion": False,
               "phases": {}, "inventories": {}, "candidates": {}, "error": None}
    try:
        library, _, _ = validate_raster_library(a.profile, a.elf)
        config, control = host_configuration(root, a.build_dir, a.out / "host-build")
        if a.out.is_relative_to(control.parent) or control.is_relative_to(a.out):
            raise ValueError("output overlaps static inventory")
        inventory = receipt(control)
        if inventory["register_pilots"] or inventory["interpreter_only"]:
            raise ValueError("unmodified static VU1 control required")
        env = replay_environment(root)
        env.update(PS2_VU1_AOT="static", PS2_VU1_REQUIRE_NATIVE="1",
                   PS2_RUNTIME_PROFILE="0", PS2_PROFILE_EE_PHASES="0",
                   PS2_REPORT_CLOCK_STRIDE="256", PS2_SKIP_DISABLED_PROFILE_SCOPES="1",
                   PS2_EE_REUSE_EVENT_BUDGET="0", PS2_EE_SUCCESSOR_LINKS="0",
                   PS2_IOP_REUSE_READY_CACHE="0", PS2_IOP_FAST_QUIET_TURNS="0",
                   PS2_IOP_COALESCE_IDLE_TURNS="0", PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0",
                   PS2_P5Q_PRESENT_PROGRESS="1", PS2_VU1_MEMO_SHADOW="0",
                   PS2_VU1_DETERMINISTIC_JOIN="0",
                   PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="0",
                   PS2_VU1_NATIVE_OVERLAP_PROFILE="0")
        env.pop("PS2_VU1_WORKER_PROFILE_WINDOW", None)
        for key in ("PS2_PROFILE_PCS", "PS2_PROFILE_HORIZON", "PS2_REPORT_HOTSPOTS",
                    "PS2_REPORT_BOUNDARY_TIMING", "PS2_PROFILE_IOP_SERVICE", "PS2_PROFILE_IOP_KERNEL"):
            env[key] = "0"
        manifest = control.parent / "vu1-objects.cmake"
        files = {"elf": a.elf, "dll": library, "static_receipt": control,
                 "static_manifest": manifest, "recording": a.recording}
        if a.async_recording:
            files["async_recording"] = a.async_recording
        if env.get("PS2_MEMCARD"):
            files["memcard"] = Path(env["PS2_MEMCARD"])
        if "memcard" not in files or not files["memcard"].is_file():
            raise ValueError("set PS2_MEMCARD to the reference memory card")
        summary["inputs"] = {key: sha(path) for key, path in files.items()}
        if p5u:
            expected = {
                "elf": "1b213a85a2c305dc0f893c007a502c93e0851d1bb7db6164f9e0b72adb074a16",
                "dll": "4f4dbcf3928713cbd08350b404b76a3754121b70a52a5ef592f81fc5f4219cec",
                "recording": "a80796a633bb0db7d65e3288b33e75f53c3441901b1e522a6f01ed65a8fb3ce4",
                "memcard": "0de2dc51044a887d0c0fc2d0379eb72dced9435aea0c8675086c4b5e40885ffe",
            }
            if any(summary["inputs"][k] != v for k, v in expected.items()):
                raise ValueError("P5u reference input identity differs")
            if len(inventory["programs"]) != 55:
                raise ValueError("P5u reference native inventory differs")
            summary["scalar_target"] = scalar_target
        summary["static_programs"] = len(inventory["programs"])
        summary["targets"] = sorted(a.targets)
        summary["environment"] = {k: v for k, v in env.items() if k.startswith("PS2_")}
        clang = shutil.which("clang")
        if clang is None:
            candidate = Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "LLVM/bin/clang.exe"
            if candidate.is_file():
                clang = str(candidate)
        if clang is None:
            raise ValueError("control clang is required")

        def build(name, manifest):
            for action, command in (
                    ("configure", [*config, "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(manifest)]),
                    ("build", ["cmake", "--build", a.out / "host-build", "--config", "Release",
                               "--target", "ee_game_runner", "--parallel", a.jobs])):
                print(f"P5t {name}: {action}", flush=True)
                with (a.out / f"{name}-{action}.log").open("wb") as log:
                    if subprocess.run(list(map(str, command)), env=env, stdout=log,
                                      stderr=subprocess.STDOUT, check=False).returncode:
                        raise ValueError(f"isolated runner {name} {action} failed")
            runner = save_runner(a.out / "host-build", a.out / ("runner-" + name))
            files["runner_" + name] = runner
            summary["inputs"]["runner_" + name] = sha(runner)
            return runner

        baseline = build("control", manifest)
        controls = [("baseline", baseline, None), ("control", baseline, None)]
        # Correctness and performance are evaluated independently for each arm.
        # The scalar probe is diagnostic only; it is never eligible for promotion.
        for mode in dict.fromkeys(a.modes):
            try:
                out = a.out / ("inventory-" + mode)
                targets = {scalar_target} if p5u and mode.startswith("scalar-cache-") else a.targets
                summary["inventories"][mode] = build_inventory(control, out, targets, mode, clang, selectors)
                runner = build(mode, out / "vu1-objects.cmake")
            except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
                summary["inventories"][mode] = {"error": str(error)}
                continue
            groups = []
            for repeat in range(1, (1 if mode in ("scalar-reuse", "site-reuse") else a.repeats) + 1):
                name = f"{mode}-r{repeat}"
                phase = run_group(a, library, [*controls, ("candidate", runner, mode)],
                                  env, name, a.recording, False, False, p5u=p5u)
                summary["phases"][name] = phase
                groups.append(phase)
                if not phase["admitted"]:
                    break
            def beats_noise(row, key):
                result = row.get(key, {})
                return result.get("gain_percent", 0) > result.get("aa_percent", 0)
            eligible = mode not in ("scalar-reuse", "site-reuse") and len(groups) == a.repeats and all(
                group["admitted"] and beats_noise(group, "wall_comparison") and
                beats_noise(group.get("late_comparison", {}), "presents_per_second")
                for group in groups)
            summary["candidates"][mode] = {"repeats": len(groups),
                "repeatable_wall_and_present_gain": eligible, "production_promotion": False}
        if not a.sync_only:
            recording = a.async_recording or a.recording
            for name, gs in (("vu1", False),
                             *((("both", True),) if a.both_async or p5u else ())):
                if not p5u:
                    label = name + "-first-service-join"
                    summary["phases"][label] = run_group(a, library, controls, env, label, recording,
                                                         True, gs, join=True)
                    continue
                # Measure repeatability for each publication policy independently,
                # then compare first-service A/A against observation B. Do not
                # conflate deterministic-but-different execution with correctness.
                for repeat in range(1, a.repeats + 1):
                    label = f"{name}-observation-aa-r{repeat}"
                    summary["phases"][label] = run_group(a, library, controls, env, label, recording,
                        True, gs, p5u=True, observation=True)
                    label = f"{name}-publication-aab-r{repeat}"
                    summary["phases"][label] = run_group(a, library,
                        [*controls, ("candidate", baseline, None)], env, label, recording,
                        True, gs, join=True, p5u=True, candidate_observation=True)
                for label, obs in (("first-service", False), ("observation", True)):
                    phase_name = f"{name}-{label}-attribution"
                    summary["phases"][phase_name] = run_group(a, library, controls, env,
                        phase_name, recording, True, gs, join=not obs,
                        p5u=True, observation=obs, attribution=True)
        # A/A across every admitted synchronous group must identify the same workload.
        identities = {(row["runs"]["baseline"]["report_digest"], row["runs"]["baseline"]["image_sha256"],
                       row["runs"]["baseline"]["trace"]["sha256"])
                      for name, row in summary["phases"].items()
                      if not row["vu1_async"] and row["admitted"]}
        summary["sync_cross_arm_identity_match"] = len(identities) == 1
        if not summary["sync_cross_arm_identity_match"]:
            for row in summary["candidates"].values():
                row["repeatable_wall_and_present_gain"] = False
        if p5u:
            summary["publication_reference_matches"] = {
                name: all(row.get("reference_image_trace_match", False) for row in phase["runs"].values())
                for name, phase in summary["phases"].items() if phase["vu1_async"]
            }
        if {key: sha(path) for key, path in files.items()} != summary["inputs"] or receipt(control) != inventory:
            raise ValueError("authenticated source inputs changed")
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        summary["error"] = str(error)
    result = a.out / ("p5u-batch.json" if p5u else "p5t-mul-cache.json")
    result.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    archive = a.out.with_suffix(".zip")
    with zipfile.ZipFile(archive, "x", zipfile.ZIP_DEFLATED) as z:
        paths = [result, *a.out.glob("*.log"), *a.out.glob("inventory-*/p5t-inventory.json")]
        for phase in summary["phases"]:
            paths.extend(path for path in (a.out / phase).rglob("*") if path.is_file())
        for path in sorted(paths):
            z.write(path, path.relative_to(a.out).as_posix())
    print("P5u batch archive:" if p5u else "P5t multiply cache archive:", archive, flush=True)
    return int(bool(summary["error"]) or len(summary["inventories"]) != len(set(a.modes)) or
               not summary.get("sync_cross_arm_identity_match", False) or
               any("error" in row for row in summary["inventories"].values()) or
               not summary["phases"] or any(not phase["admitted"] for phase in summary["phases"].values()))


if __name__ == "__main__":
    raise SystemExit(main())
