#!/usr/bin/env python3
"""P11: compare C++ optimisation levels on the validated Zen2/no-FMA baseline."""
import json
import re
import zipfile

import host_target_experiment as target
from spu2_phase_experiment import flags as clock_flags, require

P10_SHA = "7ae06af0bf0f1a36e1b2f44fc3c3f1c35fd874db04a7558ddec20f11910639b1"
ARMS = {"field-join": "-O3", "host-o2": "-O2", "host-os": "-Os"}


def config(base, arm):
    require(arm in ARMS, "unknown P11 arm")
    flags = target.build_config(base, "zen2-no-fma", True)
    return [item.replace("-O3 -DNDEBUG", ARMS[arm] + " -DNDEBUG", 1)
            if item.startswith(target.RELEASE) else item for item in flags]


def compile_evidence(log, arm):
    require(arm in ARMS, "unknown P11 arm")
    # Reuse the target validator, but separately authenticate the true
    # optimisation flag before substituting its expected O3 token.
    original = {}
    for name in ("ee_game_runner_main.cpp", "iop_kernel.cpp"):
        lines = [line for line in log.splitlines() if name in line and " -c " in line
                 and "clang++" in line and "-fprofile-instr-use=" in line]
        require(len(lines) == 1, "missing P11 compile evidence: " + name)
        observed = re.findall(r"(?:^|\s)(-O(?:[0-3szg]|fast))(?=\s|$)", lines[0])
        require(observed == [ARMS[arm]], "P11 optimisation flag differs: " + name)
        original[name] = lines[0]
    adapted = "\n".join(re.sub(r"(?<!\S)" + re.escape(ARMS[arm]) + r"(?!\S)", "-O3", line)
                        for line in original.values())
    target.build_evidence(adapted, "zen2-no-fma", True)
    return original


def matrix(eligible):
    names = ["field-join", *eligible]
    require(len(set(names)) == len(names) and set(names) <= set(ARMS), "invalid P11 arms")
    for repeat, order in enumerate((names, list(reversed(names))), 1):
        for arm in order:
            yield "host-opt", repeat, arm, True, 0, clock_flags("field-join", True)


def read_prior(p9_path, p10_path, destination):
    from replay_relaxed_host_validation import read_prior as read_p9, P9_SHA, expected_capture_fields
    from replay_ps2_patch_optimization import digest
    from replay_ps2_patch_host_pgo import sha_bytes, trace_bytes
    p9, ref = read_p9(p9_path, None)
    require(digest(p10_path) == P10_SHA, "P10 archive identity differs")
    with zipfile.ZipFile(p10_path) as archive:
        require(archive.testzip() is None and len(set(archive.namelist())) == len(archive.namelist()),
                "P10 CRC or duplicate entry")
        p10 = json.loads(archive.read("relaxed-p10.json"))
        require(p10["schema"] == "ps2-relaxed-host-validation-p10-v1" and p10["error"] is None and
                p10["prior_sha256"] == P9_SHA and len(p10["runs"]) == 16 and
                p10["deterministic_capture_parity"] and p10["all_capture_pairs_exact"] and
                p10["all_terminal_images_match_p9"] and
                p10["throughput"]["all_candidate_rates_above_control"], "P10 confirmation incomplete")
        for key in ("inputs", "library_sha256", "native_inventory", "profile_sha256", "authentication", "environment"):
            require(p10[key] == p9[key], "P10 prior identity differs: " + key)
        require(p10["runner_source"] == p9["source"], "P10 runner source differs")
        require(sha_bytes(archive.read("data-vsync.txt")) == p9["authentication"]["plan_sha256"], "P10 plan differs")
        for row in p10["runs"]:
            folder = row["folder"] + "/"
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(sha_bytes(archive.read(folder + name)) == row[key], "P10 run file differs")
            require(trace_bytes(archive.read(folder + "stdout.log")) == row["trace"], "P10 trace differs")
            require(row["fields"] == ref["fields"] == 2508 and row["raw_sha256"] == ref["raw_sha256"] and
                    row["display_sha256"] == ref["display_sha256"] and
                    row["presentation"]["window_present_succeeded"] == row["fields"] and
                    row["presentation"]["skipped_window_fields"] == 0, "P10 image or presentation differs")
            if "frames" in row:
                require(set(map(int, row["frames"])) == expected_capture_fields(row["fields"]), "P10 capture coverage differs")
                for field, frame in row["frames"].items():
                    require(sha_bytes(archive.read(folder + f"frames/field-{int(field):08d}.ppm")) ==
                            frame["sha256"], "P10 capture differs")
        for tag, receipt in p10["runners"].items():
            require(receipt == p9["runners"][tag], "P10 runner identity differs")
            hashes = {"ee_game_runner.exe": receipt["sha256"], **receipt["dependencies"]}
            for name, expected in hashes.items():
                require(name == "ee_game_runner.exe" or (name.endswith(".dll") and "/" not in name and "\\" not in name),
                        "invalid P10 runner member")
                raw = archive.read("runner-" + tag + "/" + name)
                require(sha_bytes(raw) == expected, "P10 runner member differs")
                if tag == "zen2-no-fma":
                    destination.mkdir(exist_ok=True)
                    (destination / name).write_bytes(raw)
    with zipfile.ZipFile(p9_path) as archive:
        profile = archive.read("host.profdata")
    require(sha_bytes(profile) == p9["profile_sha256"], "P11 retained profile differs")
    return p9, ref, ref["raw_sha256"], profile
