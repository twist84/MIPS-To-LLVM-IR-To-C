#!/usr/bin/env python3
"""P7: compare independent exact per-checkpoint SPU2 clock implementations."""
import json
import re
import zipfile

P6_SHA = "4c0cdcd64913c9d58776b673de29b48c58849596f532bfeb10f011c793ce770b"
ARMS = {
    "field-join": {},
    "spu2-block-clock": {"PS2_SPU2_CLOCK_FAST_PATH": "1"},
    "spu2-phase-clock": {"PS2_SPU2_PHASE_CLOCK": "1"},
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def flags(arm, relaxed):
    result = {"PS2_IOP_IDLE_SERVICE_QUANTUM": "1",
              "PS2_SPU2_CLOCK_FAST_PATH": "0", "PS2_SPU2_PHASE_CLOCK": "0"}
    result.update(ARMS[arm])
    if relaxed:
        result.update(PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="0",
                      PS2_VIF1_DETERMINISTIC_BATCH="0")
    return result


def matrix(eligible):
    names = ["field-join", *eligible]
    require(len(set(names)) == len(names) and set(names) <= set(ARMS), "invalid P7 arms")
    for repeat, order in enumerate((names, list(reversed(names))), 1):
        for arm in order:
            yield "spu2-phase", repeat, arm, True, 0, flags(arm, True)


def coverage(stdout, arm):
    block = re.findall(r"(?m)^IOP SPU2 clock fast path: enabled=(\d+) advances=(\d+)\r?$", stdout)
    phase = re.findall(r"(?m)^IOP SPU2 phase clock: enabled=1 advances=(\d+)\r?$", stdout)
    require(len(block) == 1, "missing SPU2 block-clock evidence")
    enabled, advances = map(int, block[0])
    require(enabled == int(arm == "spu2-block-clock") and
            ((advances > 0) == bool(enabled)), "SPU2 block-clock coverage differs")
    require(len(phase) == int(arm == "spu2-phase-clock") and
            (not phase or int(phase[0]) > 0), "SPU2 phase-clock coverage differs")
    return {"block_advances": advances, "phase_advances": int(phase[0]) if phase else 0}


def read_prior(path):
    from replay_ps2_patch_optimization import digest
    from replay_ps2_patch_host_pgo import sha_bytes, trace_bytes
    require(digest(path) == P6_SHA, "P6a archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None and len(set(archive.namelist())) == len(archive.namelist()),
                "P6a CRC or duplicate entry")
        data = json.loads(archive.read("relaxed-runtime.json"))
        require(data["schema"] == "ps2-relaxed-runtime-matrix-v1" and data["error"] is None and
                len(data["runs"]) == 8 and len(data["deterministic_runs"]) == 4 and
                len(data["attribution_runs"]) == 4 and
                all(r["exact"] for r in data["deterministic_runs"]), "P6a matrix incomplete")
        require(sha_bytes(archive.read("host.profdata")) == data["profile_sha256"],
                "P6a host profile hash differs")
        for label, runner in data["runners"].items():
            folder = "runner-" + label + "/"
            require(sha_bytes(archive.read(folder + "ee_game_runner.exe")) == runner["sha256"],
                    "P6a archived runner differs")
            for name, expected in runner["dependencies"].items():
                require(sha_bytes(archive.read(folder + name)) == expected, "P6a dependency differs")
        for row in [data["training"], *data["runs"], *data["deterministic_runs"], *data["attribution_runs"]]:
            folder = row.get("folder", "training") + "/"
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(sha_bytes(archive.read(folder + name)) == row[key], "P6a run file differs")
            require(trace_bytes(archive.read(folder + "stdout.log")) == row["trace"], "P6a trace differs")
        controls = [row for row in data["runs"] if row["arm"] == "field-join"]
        deterministic = [row for row in data["deterministic_runs"] if row["arm"] == "field-join"]
        require(len(controls) == 2 and len(deterministic) == 1 and
                all(row["fields"] == 2508 and row["raw_sha256"] == data["p5_control_raw_sha256"]
                    for row in controls), "P6a control differs")
        reference = deterministic[0]
    return data, reference, controls[0]["raw_sha256"]
