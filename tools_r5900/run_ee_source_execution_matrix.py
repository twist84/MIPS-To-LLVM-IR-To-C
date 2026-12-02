#!/usr/bin/env python3
"""P5o: build independently isolated EE/VU1 source candidates and replay all arms."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import zipfile

from ee_source_execution_pilot import SOURCE_MODES
from vu1_register_pilot import (host_configuration, receipt, save_runner, sha,
                                validate_pair, verify_regenerated_control, NoNativeChange)
from collect_ee_hot_ir import collect

ARMS = ("source-cop1", "source-vu0", "source-accounting", "successor-links",
        "vu1-vf-acc", "vu1-vi", "source-combined")
P5P_ARMS = ("source-accounting", "vu1-ready-prune", "vu1-fixed-stalls",
            "vu1-deferred-mac", "vu1-status-fold", "vu1-zero-mul", "p5p-combined")
P5Q_SYNC_ARMS = ("source-accounting", "vu1-state-set", "vu1-mac-liveness")
P5Q_ASYNC_ARMS = ("vu1-ready-prune", "vu1-fixed-stalls") + P5Q_SYNC_ARMS
VU1_MASKS = {"vu1-vf-acc": 1, "vu1-vi": 2, "source-combined": 3,
             "vu1-ready-prune": 4, "vu1-fixed-stalls": 8,
             "vu1-deferred-mac": 16, "vu1-status-fold": 32, "vu1-zero-mul": 64,
             "vu1-state-set": 128, "vu1-mac-liveness": 256}


def winning_configuration(rows):
    winners = [mode for mode in P5P_ARMS[:-1]
               if rows.get(mode, {}).get("repeatable_gain")]
    mask = 0
    for mode in winners:
        mask |= VU1_MASKS.get(mode, 0)
    return winners, "source-accounting" in winners, mask


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("selection", "ir", "profile", "elf", "disc", "recording", "out"):
        p.add_argument("--" + key, required=True, type=Path)
    p.add_argument("--build-dir", type=Path, default=Path("build"))
    p.add_argument("--vu1-capture", type=Path)
    p.add_argument("--jobs", type=int, default=8)
    p.add_argument("--repeats", type=int, choices=(1, 2, 3), default=2)
    p.add_argument("--max-dispatches", type=int, default=40000000)
    p.add_argument("--p5p", action="store_true", help="run the P5p compiler and expanded-accounting matrix")
    p.add_argument("--p5q-sync", action="store_true", help="P5q independent synchronous candidates")
    p.add_argument("--p5q", action="store_true", help="run P5q sync and async phases and separate diagnostics")
    p.add_argument("--async-recording", type=Path, help="optional independently recorded async PAD input for --p5q")
    p.add_argument("--p5q-async", action="store_true",
                   help="independent strict asynchronous P5q validation; accounting only after sync repeat")
    p.add_argument("--accounting-top", type=int, default=128,
                   help="P5p: select this many PCs by cost and by calls")
    p.add_argument("--modes", nargs="+", choices=tuple(dict.fromkeys(ARMS + P5P_ARMS + P5Q_SYNC_ARMS)))
    a = p.parse_args()
    if sum((a.p5p, a.p5q, a.p5q_sync, a.p5q_async)) > 1:
        p.error("select one batch")
    if a.p5q and a.modes:
        p.error("the unified P5q batch chooses independent modes automatically")
    if a.async_recording and not a.p5q:
        p.error("--async-recording is for unified --p5q")
    if a.p5q or a.p5q_async or a.p5q_sync:
        if a.repeats < 2 or a.max_dispatches <= 27500000:
            p.error("P5q requires at least two repeats and a late dispatch window")
        a.p5p = True
    order = (P5Q_ASYNC_ARMS if a.p5q_async else P5Q_SYNC_ARMS if a.p5q_sync or a.p5q
             else P5P_ARMS if a.p5p else ARMS)
    a.modes = a.modes or (P5Q_ASYNC_ARMS[:2] if a.p5q_async else order)
    if not set(a.modes).issubset(order) or not 1 <= a.accounting_top <= 512:
        p.error("select modes from the requested batch; accounting-top must be 1–512")
    for key, value in vars(a).items():
        if isinstance(value, Path):
            setattr(a, key, value.resolve())
    if (os.name != "nt" or not 1 <= a.jobs <= 16 or
            not 1 <= a.max_dispatches <= 0xffffffff):
        p.error("Windows native O5, 1–16 jobs and a valid dispatch limit required")
    if a.out.exists() or a.out.with_suffix(".zip").exists() or any(
            a.out.is_relative_to(path) or path.is_relative_to(a.out)
            for path in (a.profile, a.ir.parent, a.disc, a.build_dir)):
        p.error("fresh matrix output outside active cache, disc and build required")
    root = Path(__file__).resolve().parents[1]
    tool = root / "tools_r5900"
    if a.p5q:
        from run_p5q_batch import run_batch
        return run_batch(a, tool)
    host = a.out / "host-build"
    config, control_receipt = host_configuration(root, a.build_dir, host)
    control_receipt = control_receipt.resolve(strict=True)
    control_vu1 = receipt(control_receipt)
    if a.out.is_relative_to(control_receipt.parent):
        p.error("matrix output must not be inside the static VU1 inventory")
    capture = a.vu1_capture or control_receipt.parent.parent / "capture"
    if a.out.is_relative_to(capture) or capture.is_relative_to(a.out):
        p.error("matrix output must be outside captured VU1 inputs")
    env = os.environ.copy()
    env.update(PS2_NATIVE_ALU_CERTIFICATES="0", PS2_VU1_AOT="static",
               PS2_VU1_REQUIRE_NATIVE="1", PS2_REPORT_CLOCK_STRIDE="256",
               PS2_SKIP_DISABLED_PROFILE_SCOPES="1", PS2_EE_REUSE_EVENT_BUDGET="0",
               PS2_EE_SUCCESSOR_LINKS="0", PS2_IOP_REUSE_READY_CACHE="0",
               PS2_IOP_FAST_QUIET_TURNS="0", PS2_IOP_COALESCE_IDLE_TURNS="0",
               PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0")
    for key in ("PS2_RUNTIME_PROFILE", "PS2_PROFILE_EE_PHASES", "PS2_PROFILE_PCS",
                "PS2_PROFILE_HORIZON", "PS2_REPORT_HOTSPOTS", "PS2_REPORT_BOUNDARY_TIMING",
                "PS2_VU1_WORKER_PROFILE", "PS2_VU1_NATIVE_OVERLAP_PROFILE",
                "PS2_PROFILE_IOP_SERVICE", "PS2_PROFILE_IOP_KERNEL"):
        env[key] = "0"
    a.out.mkdir(parents=True)
    rows = {mode: {"build": None, "runs": [], "error": None}
            for mode in order if mode in a.modes}
    attachments = []
    errors = []
    host_info = {"configure": config, "control_static_receipt": str(control_receipt),
                 "control_static_sha256": sha(control_receipt), "runners": {}}
    def run(command, log):
        print(f"Running {log.name}", flush=True)
        with log.open("wb") as stream:
            result = subprocess.run(list(map(str, command)), env=env, stdout=stream,
                                    stderr=subprocess.STDOUT, check=False)
        attachments.append(log)
        return result.returncode

    def script(name, args, log):
        return run([sys.executable, tool / name, *args], log)

    def build_host(manifest, name, initial=False):
        command = [*config, "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(manifest)]
        if run(command, a.out / (name + "-configure.log")):
            raise ValueError("isolated host configure refused: " + name)
        targets = ["ee_game_runner", "ee_recomp", "vu1_recomp"] if initial else ["ee_game_runner"]
        if run(["cmake", "--build", host, "--config", "Release", "--target",
                *targets, "--parallel", a.jobs], a.out / (name + "-host-build.log")):
            raise ValueError("isolated host build refused: " + name)
        executable = save_runner(host, a.out / ("runner-" + name))
        host_info["runners"][name] = {"sha256": sha(executable), "manifest": str(manifest),
            "manifest_sha256": sha(manifest)}
        return executable

    try:
        control_runner = build_host(control_receipt.parent / "vu1-objects.cmake",
                                    "control", initial=True)
        recompiler = host / "ee_recomp.exe"
        host_info["ee_recompiler_sha256"] = sha(recompiler)
        host_info["vu1_recompiler_sha256"] = sha(host / "vu1_recomp.exe")
        attachments.append(control_receipt)
        candidates = {}
        vu1_control_error = None
        if any(mode in VU1_MASKS or mode == "p5p-combined" for mode in rows):
            try:
                flags = control_vu1["compiler_flags"]
                opts = [flag[2:] for flag in flags if flag in ("-O0", "-O1", "-O2", "-O3")]
                if len(opts) != 1:
                    raise ValueError("unsupported control VU1 optimization flags")
                reproduced = a.out / "vu1-control-reproduced"
                vu1_args = ["--build-dir", host, "--capture", capture, "--static-only",
                            "--match-static-receipt", control_receipt, "--opt", opts[0],
                            "--march", "native" if "-march=native" in flags else "generic",
                            "--jobs", a.jobs]
                if control_vu1["scalar_readiness"]:
                    vu1_args.append("--scalar-readiness")
                if a.p5q_sync or a.p5q_async:
                    vu1_args.append("--cfg-admission")
                if script("build_vu1_aot.py", [*vu1_args, "--out", reproduced],
                          a.out / "vu1-control-reproduction.log"):
                    raise ValueError("matched VU1 control rebuild refused")
                rebuilt_receipt = reproduced / "vu1-static-receipt.json"
                attachments.append(rebuilt_receipt)
                host_info["vu1_control_reproduction"] = verify_regenerated_control(
                    control_receipt, rebuilt_receipt)
            except (OSError, ValueError, KeyError) as error:
                vu1_control_error = str(error)
        expanded = a.selection
        if a.p5p and "source-accounting" in rows:
            try:
                expanded = a.out / "accounting-selection.zip"
                selection = collect(a.selection, a.ir, expanded, a.accounting_top)
                if len(selection["modules"]) > 1000:
                    raise ValueError("expanded accounting selection exceeds 1000 modules; reduce --accounting-top")
                host_info["accounting_selection"] = {
                    "modules": len(selection["modules"]),
                    "selected_exclusive_ns": selection["selected_exclusive_ns"],
                    "total_exclusive_ns": selection["total_exclusive_ns"],
                    "sha256": sha(expanded)}
                # The ZIP contains IR. Archive its provenance without copying
                # all IR again into the result ZIP.
                summary_path = a.out / "accounting-selection.json"
                summary_path.write_text(json.dumps(selection, indent=2) + "\n", encoding="utf-8")
                attachments.append(summary_path)
            except (OSError, ValueError, KeyError, zipfile.BadZipFile) as error:
                rows["source-accounting"]["error"] = str(error)
                rows["source-accounting"]["build"] = 1

        def build_vu1_variant(mode, mask):
            if vu1_control_error:
                raise ValueError(vu1_control_error)
            vu1 = a.out / ("vu1-" + mode)
            cmd = [*vu1_args, "--out", vu1, "--register-pilots", mask]
            if script("build_vu1_aot.py", cmd, a.out / (mode + "-vu1-build.log")):
                raise ValueError("matched VU1 candidate build refused")
            candidate_receipt = vu1 / "vu1-static-receipt.json"
            attachments.append(candidate_receipt)
            rows[mode]["vu1_static"] = validate_pair(control_receipt, candidate_receipt)
            candidates[mode] = (build_host(vu1 / "vu1-objects.cmake", mode),
                                candidate_receipt)

        # Independent builds complete before benchmarking. Only the
        # winners-only combined build is deferred until measurements exist.
        for mode, row in rows.items():
            if row["error"] or mode == "p5p-combined":
                continue
            try:
                if mode in SOURCE_MODES:
                    out = a.out / ("ee-" + mode)
                    code = script("build_ee_fmac_inline_experiment.py",
                        [expanded if mode == "source-accounting" else a.selection,
                         "--ir", a.ir, "--profile", a.profile,
                         "--out", out, "--mode", mode, "--jobs", a.jobs,
                         "--recompiler", recompiler, "--elf", a.elf],
                        a.out / (mode + "-ee-build.log"))
                    plan = out / "helper-plan.json"
                    if plan.is_file():
                        attachments.append(plan)
                    if code:
                        raise ValueError("EE source candidate build refused")
                if mode in VU1_MASKS:
                    build_vu1_variant(mode, VU1_MASKS[mode])
                row["build"] = 0
            except NoNativeChange as error:
                if a.p5p:
                    row["build"] = 0
                    row["skipped"] = str(error)
                else:
                    row["build"] = 1
                    row["error"] = str(error)
            except (OSError, ValueError, KeyError) as error:
                row["build"] = 1
                row["error"] = str(error)
        for mode, row in rows.items():
            if row["error"] or row.get("skipped"):
                continue
            combined_accounting = False
            if mode == "p5p-combined":
                if any(rows[m]["error"] for m in P5P_ARMS[:-1] if m in rows):
                    row["error"] = "combined replay withheld after independent failure"
                    continue
                winners, combined_accounting, mask = winning_configuration(rows)
                row["winners"] = winners
                row["combined_vu1_mask"] = mask
                if len(winners) < 2:
                    row["build"] = 0
                    row["skipped"] = "fewer than two independent repeatable gains"
                    continue
                try:
                    # At least one VU1 arm must have won. Reuse its already
                    # authenticated runner if the mask is identical.
                    existing = next((m for m in winners if VU1_MASKS.get(m) == mask), None)
                    if existing:
                        candidates[mode] = candidates[existing]
                        row["vu1_static"] = rows[existing]["vu1_static"]
                    else:
                        build_vu1_variant(mode, mask)
                    row["build"] = 0
                except NoNativeChange as error:
                    row["build"] = 0
                    row["skipped"] = str(error)
                    continue
                except (OSError, ValueError, KeyError) as error:
                    row["build"] = 1
                    row["error"] = str(error)
                    continue
            if mode == "source-combined" and any(
                    rows[m]["error"] for m in ARMS[:-1] if m in rows):
                row["error"] = "combined replay withheld after independent failure"
                continue
            for repeat in range(1, a.repeats + 1):
                name = mode + "-r" + str(repeat)
                target = a.out / name
                if mode == "p5p-combined" and combined_accounting:
                    variant = ["--experiment", a.out / "ee-source-accounting"]
                elif mode in SOURCE_MODES:
                    variant = ["--experiment", a.out / ("ee-" + mode)]
                elif mode == "successor-links":
                    variant = ["--successor-links-only"]
                else:
                    variant = ["--vu1-runner-only"]
                if mode in candidates:
                    runner, candidate_receipt = candidates[mode]
                    variant += ["--candidate-runner", runner, "--vu1-control-receipt",
                                control_receipt, "--vu1-candidate-receipt", candidate_receipt]
                if mode == "source-combined":
                    variant.append("--with-successor-links")
                code = script("replay_ee_dedup_experiment.py",
                    ["--runner", control_runner, "--elf", a.elf, "--disc", a.disc,
                     "--profile", a.profile, "--recording", a.recording,
                     "--output", target, "--max-dispatches", a.max_dispatches,
                     "--control", "--async-source-execution" if a.p5q_async else "--sync",
                     "--source-execution-check", *variant],
                    a.out / (name + ".log"))
                archive = target.with_suffix(".zip")
                if archive.is_file():
                    attachments.append(archive)
                path = target / "comparison.json"
                trial = {"returncode": code}
                if path.is_file():
                    data = json.loads(path.read_bytes())
                    trial.update(inputs=data.get("inputs"), outputs=data.get("execution_outputs"),
                                 error=data.get("error"), link_hits=data.get("successor_link_hits"),
                                 late_execution=data.get("late_execution"))
                    if all(data.get(k) for k in ("baseline", "control", "dedup")):
                        aa, ab, b = (data[k]["wall_seconds"] for k in ("baseline", "control", "dedup"))
                        mean = (aa + ab) / 2
                        trial.update(seconds=[aa, ab, b], aa_percent=abs(aa-ab)/mean*100,
                                     improvement_percent=(mean-b)/mean*100)
                    if a.p5q_async and trial.get("late_execution"):
                        late = trial["late_execution"]
                        for metric in ("guest_fields_per_second", "presents_per_second", "dispatches_per_second"):
                            x, y, z = (late[arm][metric] for arm in ("baseline", "control", "dedup"))
                            mean = (x + y) / 2
                            if mean > 0:
                                trial[metric + "_comparison"] = {"aa_percent": abs(x-y)/mean*100,
                                    "gain_percent": (z-mean)/mean*100}
                row["runs"].append(trial)
                if code or not trial.get("outputs"):
                    row["error"] = "replay correctness gate failed"
                    break
            row["repeatable_gain"] = (not row["error"] and len(row["runs"]) >= 2 and
                all(r.get("improvement_percent", 0) > r.get("aa_percent", 0) for r in row["runs"]))
            if a.p5q_async:
                row["late_repeatable_gain"] = row["repeatable_gain"] and all(
                    r.get("presents_per_second_comparison", {}).get("gain_percent", 0) >
                    r.get("presents_per_second_comparison", {}).get("aa_percent", 0)
                    for r in row["runs"])
    except (OSError, ValueError, KeyError) as error:
        errors.append(str(error))
    matched = True
    identity = None
    for row in rows.values():
        for trial in row["runs"]:
            if not trial.get("outputs"):
                continue
            inputs, outputs = trial["inputs"], trial["outputs"]
            current = (inputs["runner_sha256"], inputs["elf_sha256"],
                inputs["library_sha256"]["baseline"], inputs.get("recording_sha256"),
                inputs.get("memcard_sha256"), outputs["report_sha256"], outputs["image_sha256"])
            if identity is None:
                identity = current
            elif identity != current:
                matched = False
    summary = a.out / "matrix.json"
    summary.write_text(json.dumps({"schema": "ee-source-execution-matrix-v1",
        "cross_arm_identity_match": matched and identity is not None,
        "batch": "p5q-async" if a.p5q_async else "p5q-sync" if a.p5q_sync else "p5p" if a.p5p else "p5o",
        "host": host_info, "errors": errors, "arms": rows}, indent=2) + "\n", encoding="utf-8")
    with zipfile.ZipFile(a.out.with_suffix(".zip"), "x", zipfile.ZIP_DEFLATED) as z:
        z.write(summary, "matrix.json")
        for path in attachments:
            name = path.relative_to(a.out).as_posix() if path.is_relative_to(a.out) else "control-vu1-static-receipt.json"
            z.write(path, name)
    print("Source execution matrix archive:", a.out.with_suffix(".zip"), flush=True)
    return int(bool(errors) or not matched or identity is None or
               any(row["error"] or row["build"] != 0 or
                   (not row.get("skipped") and len(row["runs"]) != a.repeats)
                   for row in rows.values()))


if __name__ == "__main__":
    sys.exit(main())
