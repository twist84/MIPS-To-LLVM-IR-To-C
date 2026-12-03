#!/usr/bin/env python3
"""Read-only throughput evidence from retail runtime archives (not matched replay admission)."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile


NUMBER = r"(\d+(?:\.\d+)?)"
TIMING = re.compile(
    r"^EE (progress|timing): dispatched=(\d+)(?: pc=\S+)? elapsed_ms=" + NUMBER
    + r" native_ms=" + NUMBER + r" report_ms=" + NUMBER
    + r" slowest_native_pc=\S+ slowest_native_ms=" + NUMBER
    + r" iop_ms=" + NUMBER + r" compile_wait_ms=" + NUMBER + r" fields=(\d+)\s*$",
    re.MULTILINE,
)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def timing_rows(log):
    progress = []
    terminal = []
    for match in TIMING.finditer(log):
        kind, dispatches, elapsed, native, report, _, iop, compile_wait, fields = match.groups()
        row = {"dispatches": int(dispatches), "fields": int(fields),
               "elapsed_ms": float(elapsed), "native_ms": float(native),
               "report_ms": float(report), "iop_ms": float(iop),
               "compile_wait_ms": float(compile_wait)}
        if kind == "progress":
            progress.append(row)
        else:
            terminal.append(row)
    require(len(terminal) == 1, "expected exactly one terminal EE timing record")
    counters = ("dispatches", "fields", "elapsed_ms", "native_ms", "report_ms",
                "iop_ms", "compile_wait_ms")
    for before, after in zip(progress, progress[1:] + terminal):
        require(all(before[key] <= after[key] for key in counters),
                "nonmonotonic or mixed-run EE timing records")
    return progress, terminal[0]


def interval(first, last):
    delta = {key: last[key] - first[key] for key in last}
    require(delta["elapsed_ms"] > 0, "nonpositive elapsed interval")
    seconds = delta["elapsed_ms"] / 1000
    return {"first_dispatch": first["dispatches"], "last_dispatch": last["dispatches"],
            "first_field": first["fields"], "last_field": last["fields"],
            **delta, "guest_fields_per_second": delta["fields"] / seconds,
            "dispatches_per_second": delta["dispatches"] / seconds}


def ppm_receipt(archive, name):
    if name not in archive.namelist():
        return None
    data = archive.read(name)
    magic, dimensions, maximum, pixels = data.split(b"\n", 3)
    width, height = map(int, dimensions.split())
    require(magic == b"P6" and maximum == b"255" and width > 0 and height > 0
            and len(pixels) == width * height * 3, "invalid runtime PPM: " + name)
    return {"width": width, "height": height, "sha256": hashlib.sha256(data).hexdigest()}


def inspect_archive(path, first_dispatch=35000000, last_dispatch=39500000):
    require(0 <= first_dispatch < last_dispatch, "invalid dispatch window")
    with zipfile.ZipFile(path) as archive:
        require(len(set(archive.namelist())) == len(archive.namelist()),
                "duplicate archive member")
        require(archive.testzip() is None, "archive CRC failure")
        report = json.loads(archive.read("first-boot.json"))
        provenance = json.loads(archive.read("replay-provenance.json"))
        log = archive.read("boot.log").decode("utf-8", errors="replace")
        require(report["schema"] == "ee-game-run-report-v1" and
                report["snapshot_kind"] == "stopped", "terminal runtime report required")
        require(provenance["schema"] == "ee-retail-replay-provenance-v1",
                "unsupported provenance")
        progress, final = timing_rows(log)
        require(final["dispatches"] == report["dispatches"] and
                final["fields"] == report["gs_fields_started"], "timing/report mismatch")
        presentation = report["m2_gs_presentation"]
        require(presentation["guest_fields_started"] == final["fields"],
                "presentation/report field mismatch")
        attempted = presentation["window_present_attempts"]
        valid = presentation["valid_scanout_attempts"]
        presented = presentation["window_present_succeeded"]
        require(0 <= presented <= valid <= attempted,
                "invalid presentation counts")
        whole = interval(dict.fromkeys(final, 0), final)
        samples = progress + [final]
        start = next((row for row in samples if row["dispatches"] >= first_dispatch), None)
        stop = next((row for row in samples if row["dispatches"] >= last_dispatch), None)
        late = None
        if start is not None and stop is not None and start["dispatches"] < stop["dispatches"]:
            late = interval(start, stop)
        raw = ppm_receipt(archive, "gs-webgpu.ppm")
        display = ppm_receipt(archive, "gs-webgpu-display.ppm")
        if raw is not None:
            capture = presentation["captures"]["gpu_display"]
            require(capture["file_written"] and (raw["width"], raw["height"]) ==
                    (capture["width"], capture["height"]), "raw PPM/report mismatch")
        return {
            "archive": str(path), "source_revision": provenance["git_head"],
            "tracked_tree_dirty": provenance["tracked_tree_dirty"],
            "pad_replay_configured": provenance["pad0_replay_configured"],
            "environment": provenance["environment"],
            "whole_run": whole, "late_window": late,
            "guest_instruction_attempts": report["guest_instruction_attempts"],
            "presentation": {"attempts": attempted, "valid_attempts": valid,
                             "successful": presented,
                             "skipped_fields": presentation["skipped_window_fields"],
                             "successful_calls_per_second": presented * 1000 / final["elapsed_ms"],
                             "gpu_committed_draws": presentation["gpu_committed_draws"]},
            "raw_ppm": raw, "display_ppm": display,
            "aspect_transitions": re.findall(r"(?m)^\[gpu\] display aspect=(4:3|16:9|native|1:1)\r?$", log),
            "vu1_worker": report.get("vu1_worker"),
            "runtime_profile": report.get("runtime_profile"),
            "limitations": ["observational_only_not_matched_baseline",
                            "source_revision_not_binary_authentication",
                            "sampled_window_not_exact_dispatch_boundaries",
                            "guest_fields_not_unique_rendered_frames",
                            "present_calls_not_display_scanout_measurement",
                            "no_frame_time_percentiles_or_audio_underrun_measurement"],
        }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archives", nargs="+", type=Path)
    parser.add_argument("--first-dispatch", type=int, default=35000000)
    parser.add_argument("--last-dispatch", type=int, default=39500000)
    args = parser.parse_args()
    try:
        rows = [inspect_archive(path, args.first_dispatch, args.last_dispatch)
                for path in args.archives]
    except (ValueError, KeyError, TypeError, OSError, zipfile.BadZipFile) as error:
        parser.error(str(error))
    print(json.dumps({"schema": "ps2-runtime-baseline-observation-v1", "runs": rows}, indent=2))


if __name__ == "__main__":
    main()
