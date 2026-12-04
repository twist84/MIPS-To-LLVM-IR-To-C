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
LATE_TARGETS = (
    (0x00110304, 0x001102B0),
    (0x001102B0, 0x001102B0),
    (0x00110568, 0x001102B0),
    (0x001106A0, 0x001106A0),
    (0x001106F4, 0x001106A0),
    (0x00185830, 0x00185830),
    (0x00185CB0, 0x00185CB0),
    (0x0010AFF8, 0x0010A940),
)
LATE_FIRST, LATE_LAST, LATE_CAPACITY = 35000000, 39500000, 32768
P30_SHA = "857d4100a7b6da425cea597f4c45bc61dadd641dedf2cfa6828628ff509da918"
P31_SHA = "d172baa5182e104e64b21d480013ee536655bced9193feb6e6e6d7c154ca11d3"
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


CORPUS_COLUMNS = ("entry,owner,dispatch,setup,events,callbacks,callback_log_saved,"
                  "trace_complete,eligible,saved,reason,pc,replay_callbacks,"
                  "cpu,vu0,ram,scratch,tlb,runtime,trace,exit,exact").split(",")
EQUALITY = ("cpu", "vu0", "ram", "scratch", "tlb", "runtime", "trace", "exit")
RUNTIME_FIELDS = (
    "loop_safepoint_limit", "loop_safepoint_remaining", "guest_instruction_attempts",
    "loop_safepoint_yield_enabled", "reference_instruction_slots", "hle_timing_boundaries",
    "timing_observer_failed", "idle_probe_state", "idle_probe_hit_pc", "idle_probe_remaining",
    "perf_control", "cop0_clock_idle", "cop0_clock_last", "cop0_clock_count",
    "cop0_clock_compare", "cop0_clock_ip7", "cop0_clock_initialized", "perf_compat_last",
    "perf_compat_fault", "last_exception_in_bd_slot", "fastmem_word_size",
    "fastmem_other_scalar_size", "fastmem_quad_size", "pcsx2_shadow_eighth_cycles",
    "pcsx2_shadow_attempts", "pcsx2_shadow_failed", "event_budget_yield_enabled",
    "event_budget_slot_deadline", "perf_counter_0", "perf_counter_1", "scheduler_source",
    "scheduler_cycle", "scheduler_yields", "scheduler_perf_capabilities", "scheduler_perf_revoked",
)
RAM_SIZE, PAGE_SIZE = 32 * 1024 * 1024, 4096


def read_csv(path, columns):
    with path.open(newline="", encoding="ascii") as stream:
        reader = csv.DictReader(stream)
        require(reader.fieldnames == list(columns), f"invalid CSV schema: {path.name}")
        rows = []
        for row in reader:
            require(None not in row and all(v is not None for v in row.values()),
                    f"invalid CSV row: {path.name}")
            rows.append({k: int(v) for k, v in row.items()})
    return rows


def valid_event_boundary(before, after):
    return (before["event_budget_yield_enabled"] == after["event_budget_yield_enabled"] == 1 and
            0 < before["event_budget_slot_deadline"] == after["event_budget_slot_deadline"] and
            before["reference_instruction_slots"] < before["event_budget_slot_deadline"] <=
            after["reference_instruction_slots"] and
            before["scheduler_source"] == after["scheduler_source"] == 2 and
            before["scheduler_cycle"] == after["scheduler_cycle"] and
            all(before[k] == after[k] == 0 for k in
                ("scheduler_yields", "scheduler_perf_capabilities", "scheduler_perf_revoked",
                 "timing_observer_failed", "idle_probe_state", "fastmem_word_size",
                 "fastmem_other_scalar_size", "fastmem_quad_size")))


def validate_case(folder, row, *, capacity=4096):
    import struct
    files = {}
    expected = {"cpu-before.bin": 1472, "cpu-after.bin": 1472,
                "vu0-before.bin": 8800, "vu0-after.bin": 8800,
                "runtime-before.bin": len(RUNTIME_FIELDS) * 8,
                "runtime-after.bin": len(RUNTIME_FIELDS) * 8,
                "tlb-before.bin": 48 * 5 * 4, "tlb-after.bin": 48 * 5 * 4,
                "scratch-before.bin": 16384, "scratch-after.bin": 16384,
                "ram-before.bin": RAM_SIZE}
    require({p.name for p in folder.iterdir()} ==
            set(expected) | {"ram-after-delta.bin", "trace.csv"},
            "unexpected replay corpus members")
    for name, size in expected.items():
        path = folder / name
        require(path.stat().st_size == size, "replay snapshot size differs: " + name)
        files[name] = feedback.digest(path)
    require(struct.unpack_from("<I", (folder / "cpu-before.bin").read_bytes(), 548)[0] ==
            row["entry"] and
            struct.unpack_from("<I", (folder / "cpu-after.bin").read_bytes(), 548)[0] == row["pc"],
            "replay CPU entry/exit differs")
    before = dict(zip(RUNTIME_FIELDS, struct.unpack(
        f"<{len(RUNTIME_FIELDS)}Q", (folder / "runtime-before.bin").read_bytes())))
    after = dict(zip(RUNTIME_FIELDS, struct.unpack(
        f"<{len(RUNTIME_FIELDS)}Q", (folder / "runtime-after.bin").read_bytes())))
    if row["reason"] == 8:
        require(struct.unpack_from("<I", (folder / "cpu-after.bin").read_bytes(), 552)[0] == 8 and
                row["pc"] % 4 == 0 and valid_event_boundary(before, after),
                "invalid committed event-yield boundary")
    events = read_csv(folder / "trace.csv", ("attempt", "slot", "pc", "opcode", "kind", "service"))
    require(len(events) == row["events"] and 0 < len(events) <= capacity and
            events[0]["pc"] == row["entry"], "replay trace endpoints differ")
    attempt = before["guest_instruction_attempts"]
    for event in events:
        require(event["kind"] in (0, 1) and event["service"] == 0 and
                event["pc"] % 4 == 0 and 0 <= event["opcode"] <= 0xffffffff and
                event["attempt"] == attempt + (event["kind"] == 0),
                "replay trace has a missing or unsupported event")
        attempt = event["attempt"]
    require(attempt == after["guest_instruction_attempts"] and
            before["timing_observer_failed"] == after["timing_observer_failed"] == 0,
            "replay instruction accounting differs")
    files["trace.csv"] = feedback.digest(folder / "trace.csv")
    ram = bytearray((folder / "ram-before.bin").read_bytes())
    delta = folder / "ram-after-delta.bin"
    require(delta.stat().st_size % (PAGE_SIZE + 4) == 0 and
            delta.stat().st_size <= (RAM_SIZE // PAGE_SIZE) * (PAGE_SIZE + 4),
            "invalid RAM delta size")
    last = -1
    pages = 0
    with delta.open("rb") as stream:
        while index := stream.read(4):
            page, = struct.unpack("<I", index)
            data = stream.read(PAGE_SIZE)
            require(last < page < RAM_SIZE // PAGE_SIZE and len(data) == PAGE_SIZE,
                    "replay RAM delta duplicated or out of range")
            offset = page * PAGE_SIZE
            require(ram[offset:offset + PAGE_SIZE] != data, "unchanged RAM delta page")
            ram[offset:offset + PAGE_SIZE] = data
            last = page
            pages += 1
    files[delta.name] = feedback.digest(delta)
    return {"files": files, "expected_ram_after_sha256": sha(ram),
            "changed_ram_pages": pages, "runtime_before": before, "runtime_after": after}


def corpus(folder, library_sha256, *, late=False, event_yield=False):
    require(not event_yield or late, "event-yield capture requires late mode")
    selected = LATE_TARGETS if late else TARGETS
    first, last, capacity = (LATE_FIRST, LATE_LAST, LATE_CAPACITY) if late else (1, 40000000, 4096)
    rows = read_csv(folder / "receipt.csv", CORPUS_COLUMNS)
    require(len(rows) == len(selected) and
            {(r["entry"], r["owner"]) for r in rows} == set(selected),
            "not all eight selected native entry/owner pairs captured")
    captures = []
    for row in rows:
        require(row["setup"] == row["callback_log_saved"] == 1 and
                first <= row["dispatch"] <= last and 0 <= row["events"] <= capacity and
                0 <= row["callbacks"] <= 1024 and
                all(row[key] in (0, 1) for key in
                    ("trace_complete", "eligible", "saved", "exact", *EQUALITY)),
                "invalid isolated replay receipt")
        callback_path = folder / f"callbacks-{row['entry']:08x}.csv"
        callbacks = read_csv(callback_path, ("kind", "a", "b", "c", "lo", "hi", "result"))
        require(len(callbacks) == row["callbacks"] and
                all(0 <= c["kind"] <= 4 and
                    (c["kind"] >= 2 or (c["b"] in (1, 2, 4, 8, 16) and c["result"] in (0, 1)))
                    for c in callbacks), "callback receipt differs")
        case = dict(row, library=2, library_sha256=library_sha256,
                    callbacks_sha256=feedback.digest(callback_path))
        eligible = (row["trace_complete"] == 1 and row["callbacks"] == 0 and
                    row["reason"] in ((0, 2, 3, 8) if event_yield else (0, 2, 3)))
        require(bool(row["eligible"]) == eligible, "replay eligibility differs")
        case_folder = folder / f"entry-{row['entry']:08x}"
        if eligible:
            require(row["saved"] == row["exact"] == 1 and row["replay_callbacks"] == 0 and
                    all(row[key] == 1 for key in EQUALITY), "eligible isolated replay differs")
            case["snapshot"] = validate_case(case_folder, row, capacity=capacity)
        else:
            require(row["saved"] == row["exact"] == 0 and not case_folder.exists(),
                    "ineligible replay promoted")
        captures.append(case)
    require(any(c["exact"] for c in captures), "no callback-free exact replay cases")
    return {"schema": "ee-isolated-replay-corpus-v1",
            "receipt_sha256": feedback.digest(folder / "receipt.csv"),
            "runtime_fields": list(RUNTIME_FIELDS),
            "captures": captures, "exact": sum(c["exact"] for c in captures),
            "callback_dependent": sum(c["callbacks"] > 0 for c in captures),
            "diagnostic_only": True, "offline_optimised_replay_accepted": False}


def late_targets(path, p20):
    """Authenticate P30's selected modules and verify actual profile entries."""
    require(feedback.digest(path) == P30_SHA, "P30 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        require(len(names) == len(set(names)) == 48 and archive.testzip() is None,
                "P30 archive duplicate or CRC failure")
        report = json.loads(archive.read("ee-hot-owner-source.json"))
        require(report["schema"] == "ee-hot-owner-source-v1" and report["error"] is None and
                report["source"] == {"parent": "a688dba3f751c14595474f02ffeb11a024a592d9",
                                     "r5900": "55702b01b01f0b9f3b8d467a7bb10799eea68a8b"} and
                report["p29_sha256"] == "39f3f1e5f5cccb925fa9e11b675e9cc2238c3282caaa84e507118aa0d1433780",
                "P30 receipt differs")
        auth = p20["authentication"]
        receipts = report["retained_receipts"]
        require(receipts["matched-comparison.json"] == auth["ownership"]["comparison_sha256"] and
                receipts["ee_functions.json"] == auth["projected_metadata_sha256"],
                "P30 ownership receipt differs from P20")
        for name, expected in receipts.items():
            require(sha(archive.read("evidence/" + name)) == expected, "P30 retained receipt differs")
        comparison = json.loads(archive.read("evidence/matched-comparison.json"))
        metadata = json.loads(archive.read("evidence/ee_functions.json"))
        manifest = json.loads(archive.read("evidence/objects.json"))
        require(comparison["key"] == auth["ownership"]["generation"] and
                comparison["native"]["manifest_sha256"]["projected"] == receipts["objects.json"],
                "P30 object manifest differs")
        from ee_late_profile import owner_index, count_identity
        owners = owner_index(metadata)
        modules = {row["owner"]: row for row in report["rows"]}
        require(len(modules) == len(report["rows"]) == 21, "P30 owner inventory differs")
        records = {Path(row["input"]).name: row for row in manifest["objects"]}
        for row in modules.values():
            name = row["module"]
            obj = records[name]
            require(sha(archive.read("ir/" + name)) == row["ir_sha256"] ==
                    comparison["arms"]["projected"]["ir_sha256"][name] == obj["ir_sha256"] and
                    sha(archive.read("objects/" + row["object_name"])) ==
                    row["object_sha256"] == obj["sha256"] and obj["object"] == row["object_name"],
                    "P30 selected source/object differs")
        captures = []
        count_hashes = []
        for i in (1, 2):
            raw = archive.read(f"evidence/profile-{i}.csv")
            rows = list(csv.DictReader(io.StringIO(raw.decode("ascii"))))
            count_hashes.append(count_identity(rows))
            by_pc = {int(row["pc"], 16): row for row in rows}
            require(len(by_pc) == len(rows) == 2574, "P30 profile PC inventory differs")
            cases = []
            for entry, owner in LATE_TARGETS:
                row = by_pc[entry]
                require(owners[entry] == (owner, modules[owner]["module"]) and
                        int(row["calls"]) > 0 and int(row["instructions"]) > int(row["idle_charged"]) and
                        int(row["nested_ns"]) == 0, "P31 target lacks late callback-free profile evidence")
                cases.append({"entry": entry, "owner": owner, "calls": int(row["calls"]),
                              "non_idle_attempts": int(row["instructions"]) - int(row["idle_charged"]),
                              "remaining_ns": int(row["native_boundary_ns"])})
            captures.append(cases)
        require(count_hashes[0] == count_hashes[1], "P30 per-entry counts differ")
        return {"targets": captures[0], "profiles": captures, "count_identity": count_hashes[0],
                "first": LATE_FIRST, "last": LATE_LAST, "capacity": LATE_CAPACITY,
                "profile_is_not_callback_proof": True, "capture_only": True}


def read_p31(path, p20):
    require(feedback.digest(path) == P31_SHA, "P31 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(len(archive.namelist()) == len(set(archive.namelist())) == 100 and
                archive.testzip() is None, "P31 archive integrity differs")
        report = json.loads(archive.read("relaxed-runtime.json"))
        require(report["error"] is None and report["p20_prior_sha256"] == feedback.P20_SHA and
                report["p30_prior_sha256"] == P30_SHA and
                report["source"] == {"parent": "8b0b49087583707ae0f135e3d5dad398827ea5a5",
                                     "r5900": "f17e12cebb463e17ff045fe77c4a4f3be51bb950"} and
                all(report[k] == p20[k] for k in ("inputs", "native_inventory",
                                                 "library_sha256", "environment")) and
                report["p21_exact_inventory"] ==
                p20["native_shortcut"]["candidates"][feedback.EXACT]["inventory_sha256"],
                "P31 retained source or workload differs")
        reference = next(r for r in p20["deterministic_runs"] if r["arm"] == feedback.EXACT)
        runs = report["ee_transfer_runs"]
        require([r["arm"] for r in runs] == ["control", "isolated-replay"],
                "P31 run identities differ")
        for row in runs:
            prefix = row["folder"] + "/"
            require(row["returncode"] == 4 and all(row[k] == reference[k] for k in
                    ("fields", "instruction_attempts", "activation", "trace",
                     "raw_sha256", "display_sha256")), "P31 exact reference differs")
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(sha(archive.read(prefix + name)) == row[key], "P31 raw artifact differs")
            require(trace(archive.read(prefix + "stdout.log")) == reference["trace"],
                    "P31 raw trace differs")
        captured = report["ee_isolated_replay"]
        require(captured["capture_exact"] is True and captured["exact"] == 5 and
                captured["callback_dependent"] == 0 and
                sha(archive.read("ee-replay-states/receipt.csv")) == captured["receipt_sha256"],
                "P31 capture receipt differs")
        cases = captured["captures"]
        require({(c["entry"], c["owner"]) for c in cases} == set(LATE_TARGETS) and
                len(cases) == 8 and all(c["trace_complete"] == 1 and c["callbacks"] == 0 for c in cases) and
                {c["entry"] for c in cases if not c["exact"]} == {0x001102B0, 0x00110304, 0x001106A0} and
                all(c["reason"] == 8 for c in cases if not c["exact"]),
                "P31 event-yield cases differ")
        return cases


def check_event_corpus(previous, captured):
    fields = ("entry", "owner", "dispatch", "setup", "events", "callbacks",
              "callback_log_saved", "trace_complete", "reason", "pc", "callbacks_sha256")
    old = {r["entry"]: r for r in previous}
    new = captured["captures"]
    require(captured["exact"] == 8 and captured["callback_dependent"] == 0 and
            len(new) == len(old) == 8 and {r["entry"] for r in new} == set(old),
            "P32 all eight exact cases required")
    for row in new:
        require(all(row[k] == old[row["entry"]][k] for k in fields),
                "P32 invocation differs from P31")
        if old[row["entry"]]["exact"]:
            prior = old[row["entry"]]["snapshot"]
            current = row["snapshot"]
            require(all(current[k] == prior[k] for k in
                        ("expected_ram_after_sha256", "runtime_before", "runtime_after",
                         "changed_ram_pages")) and
                    all(current["files"][k] == prior["files"][k] for k in
                        ("trace.csv", "ram-before.bin", "ram-after-delta.bin",
                         "scratch-before.bin", "scratch-after.bin", "tlb-before.bin", "tlb-after.bin")),
                    "P32 previously eligible case differs")
    return True
