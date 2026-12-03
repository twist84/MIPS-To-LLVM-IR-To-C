#!/usr/bin/env python3
"""P8: isolate host C++ CPU targeting using the authenticated P7 profile."""
import json
import re
import subprocess
import zipfile

from spu2_phase_experiment import flags as clock_flags, require

P7_SHA = "41fa154e4ca0c15403fdbd02c4288085e79b082ce4e8539ea00addf0a0747462"
ARMS = {"field-join": "", "host-tune": "-mtune=znver2", "host-zen2": "-march=znver2"}
RELEASE = "-DCMAKE_CXX_FLAGS_RELEASE="
ALLOWED_CHANGES = {
    "tools_r5900/replay_relaxed_runtime.py", "tools_r5900/host_target_experiment.py",
    "tests_r5900/tools/test_relaxed_runtime.py", "docs/relaxed-runtime-baseline.md",
}


def matrix(eligible):
    names = ["field-join", *eligible]
    require(len(names) == len(set(names)) and set(names) <= set(ARMS), "invalid P8 arms")
    for repeat, order in enumerate((names, list(reversed(names))), 1):
        for arm in order:
            yield "host-target", repeat, arm, True, 0, clock_flags("field-join", True)


def build_config(config, arm):
    require(arm in ARMS, "invalid host targeting arm")
    require(sum(x.startswith(RELEASE) for x in config) == 1 and
            RELEASE + "-O3 -DNDEBUG" in config, "P8 expects generic O3 release C++ flags")
    require(not any(re.search(r"(?:-march|-mtune|-mcpu|/arch:)", x, re.I)
                    for x in config if x.startswith(("-DCMAKE_C", "-DCMAKE_EXE_LINKER_FLAGS"))),
            "existing CPU target flags contaminate experiment")
    if not ARMS[arm]:
        return list(config)
    return [x + " " + ARMS[arm] if x.startswith(RELEASE) else x for x in config]


def verify_config(config, prior):
    old = prior["build_commands"]["use"][0]
    expected = [x for x in old if not x.startswith(("-DEE_HOST_RUNTIME_PGO=", "-DEE_HOST_RUNTIME_PGO_DATA="))]
    expected[expected.index("-B") + 1] = config[config.index("-B") + 1]
    require(config == expected, "current host configuration differs from P7")


def verify_source(root, source, prior):
    require(source["r5900"] == prior["source"]["r5900"], "P7 R5900 pin changed")
    old = prior["source"]["parent"]
    subprocess.run(["git", "-C", str(root), "merge-base", "--is-ancestor", old, source["parent"]], check=True)
    changed = subprocess.check_output(
        ["git", "-C", str(root), "diff", "--name-only", old, source["parent"]], text=True).splitlines()
    require(set(changed) <= ALLOWED_CHANGES, "host build inputs changed since P7")
    return sorted(changed)


def build_evidence(log, arm):
    # Require actual recompilation of the runner and IOP kernel, not merely
    # an accepted cache option or a link-only invocation.
    result = {}
    for name in ("ee_game_runner_main.cpp", "iop_kernel.cpp"):
        lines = [line for line in log.splitlines() if name in line and " -c " in line
                 and "clang++" in line and "-fprofile-instr-use=" in line]
        require(len(lines) == 1, "missing or ambiguous P8 compile evidence: " + name)
        line = lines[0]
        require("-flto=thin" in line and "-O3" in line and
                "-Werror=profile-instr-out-of-date" in line, "host IPO/PGO flags differ")
        observed = re.findall(r"(?:^|\s)(-m(?:arch|tune|cpu)=[^\s]+)", line)
        require(observed == ([ARMS[arm]] if ARMS[arm] else []), "host target flags differ: " + name)
        result[name] = line
    return result


def read_prior(path):
    from replay_ps2_patch_optimization import digest
    from replay_ps2_patch_host_pgo import sha_bytes, trace_bytes
    require(digest(path) == P7_SHA, "P7 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None and len(set(archive.namelist())) == len(archive.namelist()),
                "P7 CRC or duplicate entry")
        data = json.loads(archive.read("relaxed-runtime.json"))
        require(data["schema"] == "ps2-relaxed-runtime-matrix-v1" and data["error"] is None and
                len(data["runs"]) == 6 and len(data["deterministic_runs"]) == 3 and
                len(data["attribution_runs"]) == 3 and all(r["exact"] for r in data["deterministic_runs"]),
                "P7 matrix incomplete")
        profile = archive.read("host.profdata")
        require(sha_bytes(profile) == data["profile_sha256"], "P7 host profile differs")
        for label, runner in data["runners"].items():
            folder = "runner-" + label + "/"
            require(sha_bytes(archive.read(folder + "ee_game_runner.exe")) == runner["sha256"],
                    "P7 runner differs")
            for name, expected in runner["dependencies"].items():
                require(sha_bytes(archive.read(folder + name)) == expected, "P7 dependency differs")
        for row in [data["training"], *data["runs"], *data["deterministic_runs"], *data["attribution_runs"]]:
            folder = row.get("folder", "training") + "/"
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(sha_bytes(archive.read(folder + name)) == row[key], "P7 run file differs")
            require(trace_bytes(archive.read(folder + "stdout.log")) == row["trace"], "P7 trace differs")
        controls = [r for r in data["runs"] if r["arm"] == "field-join"]
        deterministic = [r for r in data["deterministic_runs"] if r["arm"] == "field-join"]
        require(len(controls) == 2 and len(deterministic) == 1 and
                all(r["fields"] == 2508 and r["p6_raw_image_match"] for r in controls) and
                controls[0]["raw_sha256"] == controls[1]["raw_sha256"], "P7 control differs")
        build_evidence(archive.read("use-build.log").decode("utf-8", errors="replace"), "field-join")
    return data, deterministic[0], controls[0]["raw_sha256"], profile
