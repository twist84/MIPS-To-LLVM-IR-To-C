#!/usr/bin/env python3
"""P26 authenticated retail entry-overlay controls and execution evidence."""
import json
from pathlib import Path
import re
import statistics
import zipfile

import ee_replay_targets as targets
import replay_ee_entry_timing as timing
import replay_ee_offline as offline

P25_SHA = "b6bd4a8a4d028adb0773094d5269cc83ca9f4421a0842e75549d3e6b87bbf5c1"
P25_SOURCE = {"parent": "86d1227cc014f5bc56cf4c5755238c046f4b7c7a",
              "r5900": "ddb8a2c88fb2ef3fa2ee0709e432f70257a70b50"}
ARMS = ("retail", "control-O3", "inline")
require, digest = offline.require, offline.digest


def prepare(p22, p24, p25, out, expected_library):
    require(digest(p22) == offline.P22_SHA and digest(p25) == P25_SHA,
            "P22/P25 archive identity differs")
    with zipfile.ZipFile(p22) as archive:
        receipt = json.loads(archive.read("relaxed-runtime.json"))
        corpus = receipt["ee_isolated_replay"]
        require(receipt["source"] == offline.P22_SOURCE and receipt["error"] is None and
                receipt["library_sha256"]["projected"] == expected_library and
                corpus["capture_exact"] is True and corpus["exact"] == 8 and
                corpus["callback_dependent"] == 0 and
                targets.sha(archive.read("ee-replay-states/receipt.csv")) ==
                corpus["receipt_sha256"], "P22 corpus/retail identity differs")
    prior, libraries = timing.restore_libraries(p24, out, corpus)
    cases = {case["entry"]: case for case in corpus["captures"]}
    with zipfile.ZipFile(p25) as archive:
        require(len(archive.namelist()) == len(set(archive.namelist())) == 151 and
                archive.testzip() is None, "P25 archive CRC or duplicate failure")
        report = json.loads(archive.read("ee-entry-timing.json"))
        require(report["source"] == P25_SOURCE and report["error"] is None and
                report["p22_sha256"] == offline.P22_SHA and
                report["p24_sha256"] == timing.P24_SHA and
                report["corpus_receipt_sha256"] == corpus["receipt_sha256"] and
                report["libraries"] == libraries and
                report["compiler_sha256"] == prior["compiler_sha256"] and
                report["repetitions"] == 64 and report["rounds"] == 3 and
                targets.sha(archive.read("ee_offline_replay.exe")) ==
                report["fixture_sha256"], "P25 identity differs")
        for arm, identity in libraries.items():
            data = archive.read(f"libraries/{arm}/game-translated.dll")
            require(targets.sha(data) == identity["sha256"] and
                    len(data) == identity["bytes"], "P25 DLL differs")
        require(len(report["rows"]) == 72 and
                {(r["round"], r["arm"], r["entry"]) for r in report["rows"]} ==
                {(r, a, pc) for r in (1, 2, 3) for a in timing.ARMS for pc in cases},
                "P25 matrix incomplete")
        samples = {(arm, pc): [] for arm in timing.ARMS for pc in cases}
        for row in report["rows"]:
            name = f"round-{row['round']}-{row['arm']}-{row['entry']:08x}"
            stdout, stderr = archive.read(name + ".stdout"), archive.read(name + ".stderr")
            require(targets.sha(stdout) == row["stdout_sha256"] and not stderr and
                    targets.sha(stderr) == row["stderr_sha256"] and
                    row["library_sha256"] == libraries[row["arm"]]["sha256"],
                    "P25 raw timing receipt differs")
            parsed = timing.parse_measurement(stdout, cases[row["entry"]], 64)
            require(all(row[k] == v for k, v in parsed.items()),
                    "P25 timing statistics differ")
            samples[row["arm"], row["entry"]].extend(
                int(line.split(",")[1]) for line in stdout.decode("ascii").splitlines()[3:])
        totals = {arm: sum(statistics.median(samples[arm, pc]) for pc in cases)
                  for arm in timing.ARMS}
        require(totals == {"control-O3": 31800, "shared": 31200, "inline": 26400} and
                all(statistics.median(samples["inline", pc]) <
                    statistics.median(samples["control-O3", pc]) for pc in cases),
                "P25 inline selection differs")
    return {"libraries": libraries, "entry_median_totals_ns": totals,
            "retail_projected_sha256": expected_library,
            "p25_sha256": P25_SHA, "selected": "inline"}


def flags(out, arm):
    require(arm in ARMS, "unknown entry overlay arm")
    return {} if arm == "retail" else {
        "PS2_EE_INDEPENDENT_LIBRARY": str(out / arm / "game-translated.dll")}


def coverage(stdout, arm):
    rows = re.findall(r"(?m)^EE independent entry: pc=([0-9a-f]{8}) owner=([0-9a-f]{8}) invocations=(\d+)\r?$",
                      stdout)
    if arm == "retail":
        require(not rows and "EE independent entries: 8 validated" not in stdout,
                "overlay unexpectedly enabled")
        return {}
    require(len(rows) == 8 and "EE independent entries: 8 validated patched entry/owner pairs" in stdout,
            "overlay coverage missing")
    counts = {(int(pc, 16), int(owner, 16)): int(count) for pc, owner, count in rows}
    require(set(counts) == set(targets.TARGETS) and all(count > 0 for count in counts.values()),
            "not all eight native overlay entries actually invoked")
    return {f"{pc:08x}": {"owner": f"{owner:08x}", "invocations": count}
            for (pc, owner), count in counts.items()}


def rotated():
    for i in range(3):
        for arm in ARMS[i:] + ARMS[:i]:
            yield i + 1, arm
