#!/usr/bin/env python3
"""Exercise source-mode metadata admission and exact static inventory validation."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from ee_source_execution_pilot import owner, SOURCE_MODES
from vu1_register_pilot import validate_pair, sha, verify_regenerated_control, successor_link_hits, NoNativeChange
from run_ee_source_execution_matrix import winning_configuration
from collect_ee_hot_ir import collect
from replay_ee_dedup_experiment import late_execution_window, execution_report_digest
import zipfile
import hashlib


def rejected(fn):
    try:
        fn()
    except (ValueError, OSError, KeyError):
        return
    raise AssertionError("invalid input accepted")


def fixture(root, mask, reference=None):
    root.mkdir()
    (root / "ir").mkdir()
    obj = root / "program_0.o"
    ir = root / "ir" / "program_0.ll"
    obj.write_bytes(b"candidate" if mask else b"control")
    ir.write_text("candidate" if mask else "control")
    (root / "table.o").write_bytes(b"registration")
    p = root / "vu1-static-receipt.json"
    p.write_text(json.dumps({
        "compiler": "test", "compiler_flags": ["-O3"],
        "scalar_readiness": False, "profile_mul_corrections": False,
        "register_pilots": mask, "interpreter_only": [],
        "matched_static_receipt_sha256": sha(reference) if reference else None,
        "table_sha256": sha(root / "table.o"),
        "programs": [{"capture": "0000-test.bin", "capture_sha256": "capture",
                      "entry_pc": 0, "object": obj.name,
                      "object_sha256": sha(obj), "ir_sha256": sha(ir)}],
    }))
    return p


if __name__ == "__main__":
    assert set(SOURCE_MODES.values()) == {1, 2, 4, 7}
    assert owner({"vaddr": "0x100", "host_symbol": "a", "block_pcs": ["0x100", "0x104"]}) == (
        256, "a", (256, 260))
    with TemporaryDirectory() as temp:
        root = Path(temp)
        a = fixture(root / "a", 0)
        # Real legacy receipts omit the optional scalar-readiness field.
        data = json.loads(a.read_bytes())
        for key in ("scalar_readiness", "register_pilots", "profile_mul_corrections"):
            del data[key]
        a.write_text(json.dumps(data))
        reproduced = fixture(root / "reproduced", 0, a)
        assert verify_regenerated_control(a, reproduced)["programs"] == 1
        mismatched = fixture(root / "mismatch", 1, a)
        rejected(lambda: verify_regenerated_control(a, mismatched))
        b = fixture(root / "b", 3, a)
        assert validate_pair(a, b)["changed_objects"] == 1
        (b.parent / "program_0.o").write_bytes(b"tamper")
        rejected(lambda: validate_pair(a, b))
        (b.parent / "program_0.o").write_bytes(b"candidate")
        data = json.loads(b.read_bytes())
        data["programs"][0]["entry_pc"] = 8
        b.write_text(json.dumps(data))
        rejected(lambda: validate_pair(a, b))
    for eol in (b"\n", b"\r\n"):
        assert successor_link_hits(b"prefix" + eol + b"EE successor link hits: 30482758" + eol) == 30482758
    for raw in (b"", b"EE successor link hits: 0\n",
                b"EE successor link hits: 1\nEE successor link hits: 2\n"):
        rejected(lambda: successor_link_hits(raw))
    for mac in range(65536):
        fold = mac | (mac >> 1)
        nibble = (fold | (fold >> 2)) & 0x1111
        actual = (nibble | (nibble >> 3) | (nibble >> 6) | (nibble >> 9)) & 15
        expected = sum(1 << group for group in range(4) if mac & (15 << (group * 4)))
        assert actual == expected, (mac, actual, expected)
    assert winning_configuration({
        "source-accounting": {"repeatable_gain": True},
        "vu1-ready-prune": {"repeatable_gain": True},
        "vu1-fixed-stalls": {"repeatable_gain": False},
        "vu1-deferred-mac": {"repeatable_gain": True},
    }) == (["source-accounting", "vu1-ready-prune", "vu1-deferred-mac"], True, 20)
    with TemporaryDirectory() as temp:
        root = Path(temp)
        a = fixture(root / "a", 0)
        b = fixture(root / "b", 124, a)
        assert validate_pair(a, b)["register_pilots"] == 124
        c = fixture(root / "c", 4, a)
        (c.parent / "program_0.o").write_bytes(b"control")
        data = json.loads(c.read_bytes())
        data["programs"][0]["object_sha256"] = sha(c.parent / "program_0.o")
        c.write_text(json.dumps(data))
        try:
            validate_pair(a, c)
        except NoNativeChange:
            pass
        else:
            raise AssertionError("identical native candidate was not detected")
    with TemporaryDirectory() as temp:
        root = Path(temp)
        ir = root / "ir"
        ir.mkdir()
        metadata = json.dumps({"functions": [
            {"vaddr": "0x100", "ir_path": "first.ll", "block_pcs": ["0x100"]},
            {"vaddr": "0x200", "ir_path": "second.ll", "block_pcs": ["0x200"]},
        ]}).encode()
        (ir / "ee_functions.json").write_bytes(metadata)
        modules = {}
        for name in ("first.ll", "second.ll"):
            (ir / name).write_bytes(name.encode())
            modules[name] = sha(ir / name)
        md = hashlib.sha256(metadata).hexdigest()
        cache = {"metadata_sha256": md, "ir_hashes": modules}
        (root / "translation-cache.json").write_text(json.dumps(cache))
        profile = (b"pc,calls,dispatches,instructions,idle_charged,native_boundary_ns,nested_ns\n"
                   b"0x100,5,5,50,0,100,0\n0x200,3,3,30,0,50,0\n")
        replay = root / "profile.zip"
        with zipfile.ZipFile(replay, "w") as z:
            z.writestr("first-boot.json.pc-profile.csv", profile)
            z.writestr("translation-cache.json", json.dumps(cache))
            z.writestr("replay-provenance.json", json.dumps({"git_head": "test"}))
        selection = root / "selection.zip"
        assert len(collect(replay, ir, selection, 1)["modules"]) == 1
        expanded = root / "expanded.zip"
        assert len(collect(selection, ir, expanded, 2)["modules"]) == 2
        (ir / "second.ll").write_bytes(b"tampered")
        rejected(lambda: collect(selection, ir, root / "bad.zip", 2))
    with TemporaryDirectory() as temp:
        progress = Path(temp) / "stderr.log"
        def sample(dispatch, ms, fields):
            return (f"EE progress: dispatched={dispatch} pc=0x00100000 "
                    f"elapsed_ms={ms:.1f} native_ms=1.0 report_ms=1.0 fields={fields}\n")
        first = sample(27500000, 10000, 1000)
        last = sample(40000000, 30000, 1600)
        progress.write_text(first + "EE progress presents: dispatched=27500000 presents=1000\n" +
                            last + "EE progress presents: dispatched=40000000 presents=1570\n")
        window = late_execution_window(progress, 40000000, require_presents=True)
        assert window["presents_per_second"] == 28.5
        assert window["guest_fields_per_second"] == 30
        assert window["dispatches_per_second"] == 625000
        progress.write_text(first + last)
        rejected(lambda: late_execution_window(progress, 40000000, require_presents=True))
        progress.write_text(last + first)
        rejected(lambda: late_execution_window(progress, 40000000))
        progress.write_text(first)
        rejected(lambda: late_execution_window(progress, 40000000))
    report = {"runtime_profile": {"schema": "ee-runtime-profile-v1", "wall_ns": 10},
              "vu1_aot": {"program_profiles": []},
              "vu1_worker": {key: 0 for key in (
                  "worker_execution_ns", "worker_queue_ns", "compiled_exclusive_ns",
                  "xgkick_exclusive_ns", "controller_wait_ns", "ee_native_overlap_wall_ns")},
              "guest_instruction_attempts": 123}
    import copy
    altered = copy.deepcopy(report)
    altered["runtime_profile"]["wall_ns"] = 20
    altered["vu1_worker"]["worker_execution_ns"] = 7
    assert execution_report_digest(report, True) == execution_report_digest(altered, True)
    altered["guest_instruction_attempts"] += 1
    assert execution_report_digest(report, True) != execution_report_digest(altered, True)
    print("P5p/P5q accounting, VU1 provenance, flag folding and asynchronous gate fixtures passed")
