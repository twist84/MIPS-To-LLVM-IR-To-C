#!/usr/bin/env python3
"""Audit the exact P21 evidence and select ownership-preserving EE replay targets."""
import collections
import csv
import hashlib
import io
import json
from pathlib import Path
import tempfile
import zipfile

import ee_transfer_replay as feedback

P21_SHA = "4c862d179c9dc0cf5e92501032f655b1a4aaed46d8211a5b5aba8b99cf8b5b98"
P21_SOURCE = {"parent": "87ed95647dfae266c86ee0061b7b87ee49564816",
              "r5900": "83c09512c07925e14f6024c19e7f1d5d50ed3724"}
# A capture request is an entry/owner pair, never a newly discovered function.
# The internal entries retain their original owner, including return resumes.
TARGETS = (
    (0x00178DE8, 0x00178DE8),
    (0x001BD58C, 0x001BCEE0),
    (0x001C059C, 0x001BFE50),
    (0x00102D70, 0x00102D70),
    (0x00102E24, 0x00102D70),
    (0x00102E5C, 0x00102D70),
    (0x0019B1F0, 0x0019B1F0),
    (0x0019B45C, 0x0019B1F0),
)
require = feedback.require


def sha(data):
    return hashlib.sha256(data).hexdigest()


def trace(data):
    lines = [line for line in data.splitlines() if line.startswith(b"dispatch=")]
    require(bool(lines), "missing dispatch trace")
    return {"samples": len(lines), "sha256": sha(b"".join(line + b"\n" for line in lines))}


def audit(p20, p21):
    prior, reference = feedback.read_prior(p20)
    require(feedback.digest(p21) == P21_SHA, "P21 archive identity differs")
    with zipfile.ZipFile(p21) as archive, zipfile.ZipFile(p20) as previous:
        require(len(archive.namelist()) == len(set(archive.namelist())) == 27 and
                archive.testzip() is None, "P21 duplicate or corrupt archive members")
        receipt = json.loads(archive.read("relaxed-runtime.json"))
        require(receipt["schema"] == "ps2-relaxed-runtime-matrix-v1" and
                receipt["source"] == P21_SOURCE and receipt["error"] is None and
                receipt["p20_prior_sha256"] == feedback.P20_SHA and
                receipt["host_pgo"] == "off", "P21 source or policy differs")
        for key in ("inputs", "native_inventory", "library_sha256", "environment"):
            require(receipt[key] == prior[key], "P20/P21 workload identity differs: " + key)
        expected = prior["native_shortcut"]["candidates"][feedback.EXACT]["inventory_sha256"]
        require(receipt["p21_exact_inventory"] == expected,
                "P21 exact inventory differs")
        for i in feedback.INDICES:
            for name in (f"program_{i}.obj", f"ir/program_{i}.ll"):
                member = "inventory-" + feedback.EXACT + "/" + name
                require(sha(archive.read(member)) == expected[name] ==
                        sha(previous.read(member)), "P21 exact object/IR differs")
        runner = receipt["runners"]["control"]
        require(sha(archive.read("runner-control/ee_game_runner.exe")) == runner["sha256"],
                "P21 runner differs")
        for name, digest in runner["dependencies"].items():
            require(sha(archive.read("runner-control/" + name)) == digest,
                    "P21 runner dependency differs")
        old_state = json.loads(previous.read(reference["folder"] + "/report.json"))
        old_state.pop("vu1_worker")
        runs = receipt["ee_transfer_runs"]
        require([r["arm"] for r in runs] == ["control", "sampled"], "P21 runs differ")
        for row in runs:
            folder = row["folder"]
            require(row["returncode"] == 4, "P21 execution incomplete")
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(sha(archive.read(folder + "/" + name)) == row[key],
                        "P21 raw artifact differs")
            require(trace(archive.read(folder + "/stdout.log")) == row["trace"] ==
                    reference["trace"], "P21 trace differs")
            for key in ("raw_sha256", "display_sha256", "fields", "instruction_attempts", "activation"):
                require(row[key] == reference[key], "P21 exact reference differs: " + key)
            report = json.loads(archive.read(folder + "/report.json"))
            require(report["dispatches"] == 40000000 and not report["timing_observer_failed"],
                    "P21 execution gate differs")
            report.pop("vu1_worker")
            require(report == old_state, "P21 raw architectural report differs")
        raw = archive.read("ee-transfer-feedback.csv")
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "feedback.csv"
            path.write_bytes(raw)
            parsed = feedback.parse_feedback(path)
        recorded = receipt["ee_transfer_feedback"]
        require(recorded["capture_exact"] is True and all(recorded[key] == value
                for key, value in parsed.items()), "P21 feedback receipt differs")
        require(parsed["boundaries"] - parsed["no_dispatch"] == parsed["planned_samples"] and
                parsed["observation_gap"] == parsed["boundary_mismatch"] == 0 and
                parsed["known_source_owner"] == parsed["classified"],
                "P21 coverage is incomplete")
    stream = io.StringIO(raw.decode("ascii"))
    stream.readline()
    rows = []
    for row in csv.DictReader(stream):
        rows.append({key: int(value, 16 if key in
                     ("entry", "source_owner", "source_pc", "opcode", "destination",
                      "target_owner") else 10) for key, value in row.items()})
    return receipt, rows


def select(rows):
    entries, destinations = collections.Counter(), collections.Counter()
    types, registers = collections.Counter(), collections.Counter()
    internal = same_owner = 0
    for row in rows:
        count = row["count"]
        types[row["type"]] += count
        if row["type"] == 2:
            registers[row["rs"]] += count
        if row["source_library"] == 2:
            entries[row["entry"], row["source_owner"]] += count
        if row["target_library"] == 2:
            destinations[row["destination"], row["target_owner"]] += count
        if row["target_owner"] and row["destination"] != row["target_owner"]:
            internal += count
            if (row["source_library"], row["source_owner"]) == (
                    row["target_library"], row["target_owner"]):
                same_owner += count
    targets = []
    for entry, owner in TARGETS:
        outgoing, incoming = entries[entry, owner], destinations[entry, owner]
        require(outgoing > 0 and incoming > 0,
                f"selected entry/owner lacks bidirectional evidence: {entry:08x}")
        targets.append({"entry": entry, "owner": owner, "library": 2,
                        "outgoing": outgoing, "incoming": incoming})
    return {"type_counts": dict(types), "indirect_jump_registers": dict(registers),
            "internal_destination_samples": internal, "same_owner_internal_samples": same_owner,
            "targets": targets, "capture_only": True, "chaining_allowed": False}
