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
import refresh_ps2_patch_ir as matched
import shared_ee_ir as shared_ir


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

    def test_tail_jump_ownership_transfer(self):
        from copy import deepcopy
        def fn(name, entry, blocks, owned):
            return {"ir_path": name, "vaddr": hex(entry), "block_pcs": list(map(hex, blocks)),
                    "owned_instruction_pcs": list(map(hex, owned)), "insn_count": len(owned)}
        def write(pc, old, new):
            return {"address": hex(pc), "executable": True, "old_word": hex(old), "new_word": hex(new)}
        caller = fn("caller.ll", 0x1000, [0x1000], [0x1000, 0x1004])
        callee = fn("callee.ll", 0x2000, [0x2000, 0x2008], [0x2000, 0x2004, 0x2008, 0x200c])
        wrapper = fn("wrapper.ll", 0x3000, [0x2000, 0x2008, 0x3000],
                     [0x2000, 0x2004, 0x2008, 0x200c, 0x3000, 0x3004, 0x3008])
        left = {"functions": [caller, callee]}
        right = {"functions": [caller, wrapper]}
        old, new = {"caller.ll": "a", "callee.ll": "b"}, {"caller.ll": "c", "wrapper.ll": "d"}
        writes = [write(0x1000, 0x0c000800, 0x0c000c00), write(0x3000, 0, 0x24a50040),
                  write(0x3004, 0, 0x08000800), write(0x3008, 0, 0)]
        result = check_delta(left, right, old, new, writes)
        self.assertEqual(result["unattributed_changes"], [])
        self.assertEqual(result["tail_transfers"][0]["retained_instructions"], 4)
        self.assertEqual(result["tail_transfers"][0]["retained_blocks"], 2)
        for index, field, value in ((0, "old_word", "0x0c000801"),
                                     (1, "new_word", "0x24bf0040"),  # writes RA
                                     (1, "new_word", "0x10000001"),  # branch
                                     (1, "old_word", "0x1"),
                                     (2, "new_word", "0x0c000800"),  # JAL, not J
                                     (2, "new_word", "0x08000801"),
                                     (3, "new_word", "0x24a50040")):
            with self.subTest(index=index, value=value):
                bad = deepcopy(writes)
                bad[index][field] = value
                self.assertIn("callee.ll", check_delta(left, right, old, new, bad)["unattributed_changes"])
        for field, value in (("owned_instruction_pcs", ["0x2000", "0x2008", "0x200c", "0x3000", "0x3004", "0x3008"]),
                             ("block_pcs", ["0x2000", "0x3000"])):
            with self.subTest(field=field):
                bad = deepcopy(right)
                bad["functions"][1][field] = value
                if field == "owned_instruction_pcs":
                    bad["functions"][1]["insn_count"] = len(value)
                self.assertIn("callee.ll", check_delta(left, bad, old, new, writes)["unattributed_changes"])
        self.assertNotIn("tail_transfers", check_delta(left, right, old, new,
                         writes + [write(0x2004, 0, 1)]))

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

    def test_persistent_control_reuse_and_refusal(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            inputs = {"projection": {"original_elf": {"sha256": "original"}, "groups": ["wide"]},
                      "recompiler": "recompiler", "sources": {"source": "hash"},
                      "coverage_metadata": "metadata", "coverage_receipt": "receipt",
                      "policy": {"cold": ["--jump-table-pilot"]}, "opt": 0,
                      "native_target": matched.native_identity(0), "tooling": matched.tooling_identity(True),
                      "native": True, "sample": None}
            # Simulate a prior receipt from the reviewed predecessor.
            inputs["tooling"]["refresh_ps2_patch_ir.py"] = matched.LEGACY_CONTROL_TOOL
            key = matched.digest_json(inputs)
            source = root / ("matched-" + key[:24])
            hashes = {}
            def make_ir(directory, value):
                directory.mkdir(parents=True)
                data = f"define i32 @ee_fn_00100000() {{ ret i32 {value} }}\n".encode()
                (directory / "a.ll").write_bytes(data)
                return {"a.ll": hashlib.sha256(data).hexdigest()}
            hashes["original"] = make_ir(source / "original" / "ir", 1)
            hashes["projected"] = make_ir(source / "projected" / "ir", 2)
            native = emit_native(source, hashes, 0, 1, None)
            marker = source / "original" / "ir" / "ee_functions.json"
            shared_ir.write_json(marker, {"function_count": 1, "functions": [{"ir_path": "a.ll"}]})
            record = {"schema": "ps2-matched-patch-ir-v1", "complete": True, "runtime_executed": False,
                      "key": key, "inputs": inputs, "native": native,
                      "arms": {"original": {"ir_sha256": hashes["original"], "modules": 1,
                                             "metadata_sha256": shared_ir.digest(marker),
                                             "coverage": {"missing_dispatch_entries": [], "missing_production_block_pcs": []}}}}
            receipt = source / "matched-comparison.json"
            shared_ir.write_json(receipt, record)
            current = dict(inputs, tooling=matched.tooling_identity(True),
                           projection={"original_elf": {"sha256": "original"}, "groups": ["sprite"]},
                           control={"key": key, "receipt_sha256": shared_ir.digest(receipt)})
            target = root / "candidate"
            fresh = {"original": make_ir(target / "original" / "ir", 1),
                     "projected": make_ir(target / "projected" / "ir", 3)}
            result = emit_native(target, fresh, 0, 1, None, prior=source, inputs=current)
            self.assertEqual((result["control_reused"], result["control_emitted"], result["emitted"]), (1, 0, 1))
            original_object = source / "original" / "objects" / "a.o"
            copied = target / "original" / "objects" / "a.o"
            self.assertEqual(copied.read_bytes(), original_object.read_bytes())
            copied.write_bytes(b"candidate tamper")
            self.assertNotEqual(copied.read_bytes(), original_object.read_bytes())
            for field in ("recompiler", "coverage_receipt", "native_target", "policy"):
                with self.subTest(field=field), self.assertRaises(ValueError):
                    matched.control_receipt(source, dict(current, **{field: "different"}))
            with self.assertRaises(ValueError):
                matched.load_control(source, current, fresh["projected"])
            original_object.write_bytes(b"source tamper")
            with self.assertRaises(ValueError):
                matched.load_control(source, current, fresh["original"])


if __name__ == "__main__":
    unittest.main()
