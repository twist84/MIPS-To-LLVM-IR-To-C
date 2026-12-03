#!/usr/bin/env python3
"""Authenticated P20 exact-inventory reuse and bounded EE transfer diagnostics."""
import csv
import hashlib
import json
from pathlib import Path
import shutil
import zipfile

P20_SHA = "e577d318425b9c7acbdb1f0f93a021e8ebd16343e743c7dd524c0d7e16a88156"
EXACT = "vu1-final-exact"
INDICES = (28, 44, 46, 49, 52)
FIRST, LAST, STRIDE = 1, 40000000, 257
HEADER = ("entry,source_library,source_owner,source_pc,opcode,destination,"
          "target_library,target_owner,type,rs,rt,annulled,reason,status,count").split(",")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def hashes(folder):
    return {p.relative_to(folder).as_posix(): digest(p)
            for p in folder.rglob("*") if p.is_file()}


def read_prior(path):
    require(digest(path) == P20_SHA, "P20 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(len(archive.namelist()) == len(set(archive.namelist())) and
                archive.testzip() is None, "P20 archive duplicate/CRC failure")
        receipt = json.loads(archive.read("relaxed-runtime.json"))
        require(receipt["schema"] == "ps2-relaxed-runtime-matrix-v1" and
                receipt["error"] is None and len(receipt["runs"]) == 9 and
                len(receipt["deterministic_runs"]) == 3 and
                receipt["source"] == {
                    "parent": "3d47bc7b1f2f5babf796ba516e620c59b5c0c333",
                    "r5900": "560e0a7cd6209d5289c46daae314f7b46e913bcc"},
                "P20 source or matrix differs")
        row, = [r for r in receipt["deterministic_runs"] if r["arm"] == EXACT]
        require(row["exact"] and all(row["comparison"][k] for k in
                ("guest_report_match", "trace_match", "raw_image_match", "activation_match")) and
                row["fields"] == 2508 and row["instruction_attempts"] == 12137370490,
                "P20 exact arm not qualified")
        for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                          ("gs-webgpu-display.ppm", "display_sha256")):
            require(hashlib.sha256(archive.read(row["folder"] + "/" + name)).hexdigest() ==
                    row[key], "P20 reference artifact differs")
        expected = receipt["native_shortcut"]["candidates"][EXACT]["inventory_sha256"]
        baseline = receipt["native_inventory"]
        members = {f"{prefix}program_{i}.{suffix}" for i in INDICES
                   for prefix, suffix in (("", "obj"), ("ir/", "ll"))}
        changed = {name for name in members if "program_44." not in name}
        require(set(expected) == set(baseline) and
                {name for name in baseline if expected[name] != baseline[name]} == changed,
                "P20 exact inventory changes differ")
        for name in members:
            require(hashlib.sha256(archive.read("inventory-" + EXACT + "/" + name)).hexdigest() ==
                    expected[name], "P20 archived exact object/IR differs: " + name)
    return receipt, row


def restore(path, receipt, native, inventory, out):
    require(inventory == receipt["native_inventory"] and hashes(native) == inventory,
            "P20 base native inventory differs")
    expected = receipt["native_shortcut"]["candidates"][EXACT]["inventory_sha256"]
    folder = out / ("inventory-" + EXACT)
    shutil.copytree(native, folder)
    with zipfile.ZipFile(path) as archive:
        for index in INDICES:
            for name in (f"program_{index}.obj", f"ir/program_{index}.ll"):
                data = archive.read("inventory-" + EXACT + "/" + name)
                require(hashlib.sha256(data).hexdigest() == expected[name],
                        "P20 archived candidate differs")
                (folder / name).write_bytes(data)
    require(hashes(folder) == expected and hashes(native) == inventory,
            "P20 exact restoration differs or base changed")
    return folder, expected


def parse_feedback(path, first=FIRST, last=LAST, stride=STRIDE):
    with Path(path).open(newline="", encoding="ascii") as stream:
        reader = csv.reader(stream)
        meta = next(reader)
        require(len(meta) == 15 and meta[0] == "ee_transfer_feedback_v1",
                "invalid transfer feedback receipt")
        (begin, end, step, seen_first, seen_last, boundaries, classified,
         unclassified, unverified, overflow, no_dispatch, mismatch, gap, row_count) = map(int, meta[1:])
        require((begin, end, step) == (first, last, stride) and
                first <= seen_first <= seen_last <= last and
                (seen_first - first) % stride == 0 and (seen_last - first) % stride == 0 and
                0 < row_count <= 262144 and classified > 0 and overflow == 0 and
                min(unclassified, unverified, no_dispatch, mismatch, gap) >= 0 and
                boundaries == classified + unclassified + unverified and
                unverified == no_dispatch + mismatch + gap,
                "transfer feedback coverage accounting differs")
        require(next(reader) == HEADER, "invalid transfer feedback columns")
        total = 0
        rows = []
        keys = set()
        for raw in reader:
            require(len(raw) == len(HEADER), "invalid transfer row length")
            values = tuple(int(value, 16 if i in (0, 2, 3, 4, 5, 7) else 10)
                           for i, value in enumerate(raw))
            entry, library, owner, pc, opcode, dest, target_lib, target_owner, kind, rs, rt, annul, reason, status, count = values
            require(all(0 <= v <= 0xffffffff for v in values[:-1]) and
                    all(v % 4 == 0 for v in (entry, owner, pc, dest, target_owner)) and
                    library in (0, 1, 2) and target_lib in (0, 1, 2) and
                    (library == 0) == (owner == 0) and
                    (target_lib == 0) == (target_owner == 0) and
                    kind <= 5 and rs in (*range(32), 255) and rt in (*range(32), 255) and
                    annul in (0, 1) and reason in (0, 2, 3) and status in (0, 1) and
                    count > 0 and values[:-1] not in keys,
                    "invalid or duplicated transfer row")
            keys.add(values[:-1])
            total += count
            rows.append(dict(zip(HEADER, values)))
        require(len(rows) == row_count and total == classified,
                "transfer row count or frequency differs")
    rows.sort(key=lambda r: -r["count"])
    return {"sha256": digest(path), "first": first, "last": last, "stride": stride,
            "first_seen": seen_first, "last_seen": seen_last,
            "planned_samples": (last - first) // stride + 1,
            "boundaries": boundaries, "classified": classified, "unclassified": unclassified,
            "unverified": unverified, "no_dispatch": no_dispatch, "boundary_mismatch": mismatch,
            "observation_gap": gap, "unique_rows": row_count,
            "known_source_owner": sum(r["count"] for r in rows if r["source_owner"]),
            "known_target_owner": sum(r["count"] for r in rows if r["target_owner"]),
            "top_transfers": rows[:100],
            "diagnostic_only": True, "target_owner_is_lookup_candidate": True}
