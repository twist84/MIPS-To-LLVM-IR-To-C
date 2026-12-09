"""Offline host-PGO training evidence qualification and profile merging.

The native C++23 supervisor performs the actual replay. This development
tool does not launch a game, change guest IR, or modify a native generation.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def load(path):
    return json.loads(path.read_text(encoding="utf-8"))


def comparable_report(report):
    for key in ("worker_execution_ns", "worker_queue_ns", "controller_wait_ns"):
        require(type(report["vu1_worker"].pop(key)) is int, "Invalid worker timing")
    return report


def trace(path):
    with path.open("rb") as stream:
        lines = [line.rstrip(b"\r\n") for line in stream if line.startswith(b"dispatch=")]
    require(len(lines) == 169587, "Incomplete deterministic dispatch trace")
    return hashlib.sha256(b"\n".join(lines)).hexdigest()


def replay(folder):
    receipt_path = folder / "session.json"
    report_path = folder / "runner-report.json"
    log_path = folder / "runner.log"
    receipt = load(receipt_path)
    report = load(report_path)
    require(receipt["schema"] == "ps2-native-replay-session-v1", "Unexpected session schema")
    require(receipt["exit_code"] == 4 and receipt["timed_out"] is False
            and receipt["expansion_budget_reached"] is False
            and receipt["max_dispatches"] == 40000000
            and receipt["miss_budget"] == 128
            and receipt["expanded_functions"] == 91, "Incomplete training workload")
    require(receipt["report"]["sha256"] == sha256(report_path)
            and receipt["log_sha256"] == sha256(log_path), "Replay receipt digest differs")
    require(report["dispatches"] == 40000000
            and report["guest_instruction_attempts"] == 12142594038
            and report["gs_fields_started"] == 2509
            and report["vu1_aot"]["native_runs"] == 382637
            and report["vu1_aot"]["native_pairs"] == 446587399
            and report["vu1_aot"]["interpreter_fallbacks"] == 0
            and report["vu1_worker"]["submitted_jobs"] == 55730
            and report["m2_gs_presentation"]["window_present_succeeded"] == 2509,
            "Unexpected retained gameplay workload")
    images = {name: sha256(folder / name) for name in (
        "gs-display.ppm", "gs-upload.ppm", "gs-webgpu.ppm", "gs-webgpu-display.ppm")}
    env = dict(receipt["runner_environment"])
    env.pop("PS2_EE_ORC_OBJECT_CACHE")
    require(env.get("PS2_GS_PACKED_DIRECT", "0") == "0"
            and env.get("PS2_RUNTIME_PROFILE") == "0", "Unexpected training policy")
    output_options = ("--report=", "--gs-snapshot=", "--gs-upload-snapshot=",
                      "--gs-webgpu-snapshot=", "--hot-expand-dir=")
    arguments = [next((prefix for prefix in output_options if arg.startswith(prefix)), arg)
                 for arg in receipt["runner_arguments"]]
    equivalent = {
        "report": comparable_report(report),
        "trace": trace(log_path),
        "images": images,
        "environment": env,
        "arguments": arguments,
        "admissions": receipt["ordinary_discovery_admissions"],
        "journal": receipt["ordinary_discovery_journal"],
        "elf_sha256": receipt["elf_sha256"],
        "selection": receipt["selection"],
        "orc_bridge_sha256": receipt["orc_bridge_sha256"],
    }
    require(len(equivalent["admissions"]) == 91, "Incomplete discovery admissions")
    return receipt, equivalent


def merge(sdk, build, reference, training, output):
    stamp = (build / "host-pgo-build.identity").read_bytes().decode("utf-8")
    identity = dict(line.split("=", 1) for line in stamp.splitlines())
    runner = build / "replay" / "ee_game_runner.exe"
    profdata = sdk / "bin" / "llvm-profdata.exe"
    require(sha256(runner) == identity["runner_sha256"]
            and sha256(profdata) == identity["profdata_sha256"]
            and sha256(sdk / "bin" / "clang++.exe") == identity["clang_sha256"],
            "Training runner or SDK differs from build receipt")
    ref, control = replay(reference)
    trained, candidate = replay(training)
    require(control == candidate, "Training diverged from the retained deterministic replay")
    require(trained["runner_sha256"] == identity["runner_sha256"]
            and ref["runner_sha256"] != trained["runner_sha256"],
            "Training did not use the recorded distinct instrumented runner")
    raw = training / "default.profraw"
    require(raw.is_file() and raw.stat().st_size > 0, "Missing native instrumentation profile")
    require(list(training.glob("*.profraw")) == [raw], "Unexpected additional raw profiles")
    receipt_path = output.with_name(output.name + ".json")
    pending = output.with_name(output.name + ".tmp")
    require(not any(p.exists() for p in (output, receipt_path, pending)), "Profile output must be fresh")
    raw_hash = sha256(raw)
    training_hash = sha256(training / "session.json")
    reference_hash = sha256(reference / "session.json")
    subprocess.run([str(profdata), "merge", "-o", str(pending), str(raw)], check=True)
    summary = subprocess.check_output([str(profdata), "show", str(pending)], text=True)
    for label in ("Total functions", "Maximum function count"):
        match = re.search(rf"^{label}:\s*([0-9]+)", summary, re.MULTILINE)
        require(match and int(match[1]) > 0, f"Empty merged profile: {label}")
    require(sha256(raw) == raw_hash and sha256(runner) == identity["runner_sha256"]
            and sha256(training / "session.json") == training_hash
            and sha256(reference / "session.json") == reference_hash,
            "Training input changed during profile merge")
    receipt = {
        "schema": "ps2-host-pgo-v1",
        "build_identity": stamp,
        "profile_sha256": sha256(pending),
        "raw_sha256": raw_hash,
        "training_session_sha256": training_hash,
        "reference_session_sha256": reference_hash,
        "training_report_sha256": trained["report"]["sha256"],
        "reference_report_sha256": ref["report"]["sha256"],
        "trace_sha256": candidate["trace"],
        "framebuffers": candidate["images"],
        "profile_summary": summary,
    }
    pending.rename(output)
    with receipt_path.open("x", encoding="utf-8") as stream:
        json.dump(receipt, stream, indent=2)
        stream.write("\n")
    print(summary)
    print(f"Qualified host profile: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("sdk", "build", "reference", "training", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    merge(**{key: value.resolve() for key, value in vars(args).items()})


if __name__ == "__main__":
    main()
