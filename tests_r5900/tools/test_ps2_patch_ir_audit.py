"""Instruction comment evidence must not be confused with block entries."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from audit_ps2_patch_ir import scan_modules


class AuditTests(unittest.TestCase):
    def test_positive_comment_evidence(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp).resolve()
            data = (b"  ; 0x100004: lui\n  ; 0x100008: nop\n"
                    b"  ; 0x100004: lui\n  ; other 0x10000c: not evidence\n")
            (directory / "a.ll").write_bytes(data)
            meta = {"functions": [{"ir_path": "a.ll", "block_pcs": ["0x100000"]}]}
            hashes, evidence = scan_modules(directory, meta,
                ["0x00100004", "0x00100008", "0x0010000C"])
            self.assertEqual(hashes, {"a.ll": hashlib.sha256(data).hexdigest()})
            self.assertEqual(evidence, {"0x00100004": {"a.ll": ["lui", "lui"]},
                                        "0x00100008": {"a.ll": ["nop"]},
                                        "0x0010000C": {}})
            (directory / "unowned.ll").write_bytes(b"")
            with self.assertRaises(ValueError):
                scan_modules(directory, meta, ["0x00100004"])

    def test_duplicate_and_escape(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp).resolve()
            (directory / "a.ll").write_bytes(b"")
            for names in (["a.ll", "a.ll"], ["../a.ll"]):
                with self.assertRaises(ValueError):
                    scan_modules(directory, {"functions": [
                        {"ir_path": name} for name in names]}, ["0x00100004"])


if __name__ == "__main__":
    unittest.main()
