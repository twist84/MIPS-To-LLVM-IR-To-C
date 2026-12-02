"""Matched patch coverage, overlapping instruction ownership and native reuse."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from refresh_ps2_patch_ir import coverage_reference, check_delta, exact_owners, emit_native
import run_game


class MatchedPatchTests(unittest.TestCase):
    def test_coverage_reference_is_not_native_provenance(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            metadata, receipt = root / "ee_functions.json", root / "translation-cache.json"
            value = {"function_count": 1, "functions": [{"ir_path": "a.ll"}]}
            metadata.write_text(json.dumps(value), encoding="utf-8")
            record = {"schema": run_game.CACHE_SCHEMA, "inputs": {"ELF": "old"},
                      "metadata_sha256": hashlib.sha256(metadata.read_bytes()).hexdigest(),
                      "ir_hashes": {"a.ll": "historical"}}
            receipt.write_text(json.dumps(record), encoding="utf-8")
            self.assertEqual(coverage_reference(metadata, receipt, {"sha256": "old"}), value)
            with self.assertRaises(ValueError):
                coverage_reference(metadata, receipt, {"sha256": "different"})
            metadata.write_text(json.dumps({**value, "function_count": 2}), encoding="utf-8")
            with self.assertRaises(ValueError):
                coverage_reference(metadata, receipt, {"sha256": "old"})

    def test_overlapping_owners_and_unrelated_changes(self):
        def fn(name, block, pcs):
            return {"ir_path": name, "block_pcs": [block], "owned_instruction_pcs": pcs,
                    "insn_count": len(pcs)}
        meta = {"functions": [fn("a.ll", "0x1000", ["0x1000", "0x1004"]),
                              fn("b.ll", "0x1004", ["0x1004"]),
                              fn("c.ll", "0x2000", ["0x2000"])]}
        writes = [{"address": "0x1004", "executable": True, "old_word": "0", "new_word": "1"}]
        old = {"a.ll": "1", "b.ll": "2", "c.ll": "3"}
        new = {"a.ll": "4", "b.ll": "2", "c.ll": "5"}
        result = check_delta(meta, meta, old, new, writes)
        self.assertEqual(result["owners"]["projected"]["0x1004"], ["a.ll", "b.ll"])
        self.assertEqual(result["unchanged_affected"], ["b.ll"])
        self.assertEqual(result["unattributed_changes"], ["c.ll"])
        self.assertEqual(result["lost_blocks"], [])
        meta["functions"][0]["owned_instruction_pcs"] = ["0x1000", "0x1000"]
        with self.assertRaises(ValueError):
            exact_owners(meta, ["0x1004"])

    def test_real_native_reuse(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            hashes = {}
            for arm, value in (("original", 1), ("projected", 2)):
                ir = root / arm / "ir"
                ir.mkdir(parents=True)
                sources = {"a.ll": "define i32 @ee_fn_00100000() { ret i32 7 }\n",
                           "b.ll": f"define i32 @ee_fn_00100004() {{ ret i32 {value} }}\n"}
                hashes[arm] = {}
                for name, source in sources.items():
                    path = ir / name
                    path.write_bytes(source.encode())
                    hashes[arm][name] = hashlib.sha256(path.read_bytes()).hexdigest()
            result = emit_native(root, hashes, 0, 1, None)
            self.assertTrue(result["complete"])
            self.assertEqual((result["reused"], result["emitted"]), (1, 1))
            self.assertEqual(result["misses"], {"b.ll": "ir_changed"})
            self.assertEqual((root / "original/objects/a.o").read_bytes(),
                             (root / "projected/objects/a.o").read_bytes())
            self.assertNotEqual((root / "original/objects/b.o").read_bytes(),
                                (root / "projected/objects/b.o").read_bytes())


if __name__ == "__main__":
    unittest.main()
