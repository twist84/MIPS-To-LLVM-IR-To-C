#!/usr/bin/env python3
"""Exercise source-mode metadata admission and exact static inventory validation."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from ee_source_execution_pilot import owner, SOURCE_MODES
from vu1_register_pilot import validate_pair, sha, verify_regenerated_control, successor_link_hits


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
    print("P5o source and VU1 provenance fixtures passed")
