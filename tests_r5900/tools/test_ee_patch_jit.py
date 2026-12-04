"""Conservative patch owner selection regressions."""
import copy
import hashlib
import os
from pathlib import Path
import sys
import unittest
from tempfile import TemporaryDirectory
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from prepare_ee_patch_jit import (audit_group_ownership, authenticate_native, main, patch_jit_command,
                                  replacement_owners, stage_identity)


def function(entry, words, blocks):
    return {"vaddr": hex(entry), "owned_instruction_pcs": list(map(hex, words)),
            "block_pcs": list(map(hex, blocks)), "insn_count": len(words),
            "unsupported_count": 0}


class PatchJitTest(unittest.TestCase):
    def setUp(self):
        self.meta = {"function_count": 2, "functions": [
            function(0x1000, [0x1000, 0x1004, 0x1008], [0x1000]),
            function(0x2000, [0x2000, 0x2004], [0x2000])]}
        self.receipt = {"writes": [{"address": "0x1004", "old_word": "0x1",
                                   "new_word": "0x2", "timing": 1,
                                   "status": "file_backed", "executable": True}]}

    def test_internal_instruction_selects_owner(self):
        result = replacement_owners(self.meta, self.receipt)
        self.assertEqual([entry[0]["vaddr"] for entry in result], ["0x1000"])

    def test_all_instruction_owners(self):
        other = self.meta["functions"][1]
        other["owned_instruction_pcs"].append("0x1004")
        other["insn_count"] += 1
        self.assertEqual(len(replacement_owners(self.meta, self.receipt)), 2)

    def test_shared_dispatch_refused(self):
        other = self.meta["functions"][1]
        other["owned_instruction_pcs"].append("0x1000")
        other["block_pcs"].append("0x1000")
        other["insn_count"] += 1
        with self.assertRaisesRegex(ValueError, "shared dispatch"):
            replacement_owners(self.meta, self.receipt)

    def test_unowned_or_unsupported_refused(self):
        for update in ({"address": "0x3000"}, {"timing": 0},
                       {"executable": False}, {"new_word": "0x1"}):
            receipt = copy.deepcopy(self.receipt)
            receipt["writes"][0].update(update)
            with self.assertRaises(ValueError):
                replacement_owners(self.meta, receipt)
        self.meta["functions"][0]["unsupported_count"] = 1
        with self.assertRaisesRegex(ValueError, "unsupported instructions"):
            replacement_owners(self.meta, self.receipt)

    def test_group_audit_does_not_admit_unowned_words(self):
        from common.ps2_patches import parse_pnach
        from test_ee_patch_vsync import make_elf
        with TemporaryDirectory() as temporary:
            elf = Path(temporary) / "fixture.elf"
            make_elf(elf, 1)
            data = elf.read_bytes()
        metadata = {"function_count": 1, "functions": [
            function(0x100040, [0x100040], [0x100040])]}
        pnach = parse_pnach(
            b"[Owned]\npatch=1,EE,20100040,extended,26100002\n"
            b"[Unowned]\npatch=1,EE,20100044,extended,00000000\n"
            b"[No Interlacing (test)]\npatch=1,EE,20100080,extended,00000001\n")
        rows = audit_group_ownership(data, pnach, metadata)
        self.assertEqual([row["name"] for row in rows],
                         ["Owned", "Unowned", "No Interlacing (test)"])
        self.assertTrue(rows[0]["ownership_eligible"])
        self.assertEqual(rows[0]["replacement_owners"], ["0x100040"])
        self.assertFalse(rows[1]["ownership_eligible"])
        self.assertEqual(rows[1]["unowned_changed_words"], ["0x00100044"])
        nearby = rows[1]["normalized_words"][0]["nearby_original_words"]
        self.assertIn({"address": "0x00100040", "original_word": "0x26100001",
                       "instruction_owners": ["0x00100040"],
                       "dispatch_owners": ["0x00100040"]}, nearby)
        self.assertEqual(rows[2]["kind"], "ram")
        self.assertFalse(rows[2]["ownership_eligible"])
        selected = audit_group_ownership(data, pnach, metadata, ["Owned"])
        self.assertNotIn("ownership_eligible", selected[1])
        with self.assertRaisesRegex(ValueError, "available"):
            audit_group_ownership(data, pnach, metadata, ["No Interlacing"])
        with patch.object(sys, "argv", ["prepare", "game.elf", "--audit-groups", "--execute"]):
            with self.assertRaises(SystemExit) as result:
                main()
            self.assertEqual(result.exception.code, 1)

    def test_bounded_cfg_probe_candidates(self):
        from common.elf_patch_projection import load_segments
        from prepare_ee_patch_jit import owner_inventory
        from probe_ee_patch_jit import candidate_entries, direct_target, describe_lift
        from test_ee_patch_vsync import make_elf
        with TemporaryDirectory() as temporary:
            elf = Path(temporary) / "fixture.elf"
            make_elf(elf, 1)
            data = elf.read_bytes()
        metadata = {"function_count": 1, "functions": [
            function(0x100008, [0x100008, 0x10000c], [0x100008])]}
        inventory = owner_inventory(metadata)
        candidates = candidate_entries(data, load_segments(data)[0], 0x100044, inventory[2])
        self.assertEqual(candidates[0]["entry"], 0x100040)
        self.assertEqual(candidates[0]["jal_sources"], [0x100008])
        self.assertEqual(candidates[1]["entry"], 0x100010)
        self.assertTrue(candidates[1]["gap_start_heuristic"])
        self.assertEqual(direct_target(0x19b1f4, 0x0810a900), 0x42a400)
        self.assertEqual(direct_target(0x42a420, 0x08066c7f), 0x19b1fc)
        self.assertIsNone(direct_target(0x100040, 0x26100001))
        record = {"words": [(0x100008, 1), (0x100010, 0)], "blocks": [0x100008, 0x100010],
                  "ir_sha256": "test"}
        report = describe_lift(record, 0x100008, {0x100010}, inventory)
        self.assertEqual(report["lost_words"], ["0x0010000C"])
        self.assertEqual(report["added_blocks"], ["0x00100010"])
        self.assertEqual(report["covered_changed_words"], ["0x00100010"])
        self.assertEqual(report["unowned_instruction_count"], 1)

    def test_private_stage_identity(self):
        with TemporaryDirectory() as temporary:
            stage = Path(temporary)
            owner = stage / "owner-00001000"
            owner.mkdir()
            files = {"inventory.txt": b"EE_PATCH_JIT_V1\n1\n4096\n",
                     "vsync.txt": b"plan", "owner-00001000/plan.txt": b"owner",
                     "owner-00001000/module.ll": b"ir"}
            for name, data in files.items():
                (stage / name).write_bytes(data)
            digest = lambda data: hashlib.sha256(data).hexdigest()
            records = [{"entry": 0x1000, "plan_sha256": digest(b"owner"),
                        "ir_sha256": digest(b"ir")}]
            expected = {name: digest(data) for name, data in files.items()}
            self.assertEqual(stage_identity(stage, records), expected)
            (stage / "vsync.txt").write_bytes(b"changed")
            self.assertNotEqual(stage_identity(stage, records), expected)
            (owner / "module.ll").write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "staged patch owner changed"):
                stage_identity(stage, records)

    def test_native_identity_refuses_modified_library(self):
        with TemporaryDirectory() as temporary:
            work = Path(temporary)
            ir = work / "ir"
            ir.mkdir()
            marker = ir / "ee_functions.json"
            marker.write_bytes(b"metadata")
            elf, recomp, runner, bridge = [work / name for name in
                                         ("game.elf", "recomp", "runner", "bridge")]
            for path in (elf, recomp, runner, bridge):
                path.write_bytes(path.name.encode("ascii"))
            library = work / ("game-translated.dll" if os.name == "nt" else
                              "libgame-translated.dylib" if sys.platform == "darwin" else
                              "libgame-translated.so")
            library.write_bytes(b"native")
            import json
            import run_game
            digest = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
            snapshot = {"schema": run_game.CACHE_SCHEMA, "inputs": {},
                        "emit_opt": 0, "ir_pipeline": None, "native_target": None,
                        "metadata_sha256": digest(marker), "library_sha256": digest(library)}
            receipt = work / "translation-cache.json"
            receipt.write_text(json.dumps(snapshot), encoding="utf-8")
            with patch("run_game.translation_inputs", return_value={}):
                self.assertEqual(authenticate_native(elf, work, recomp, runner, bridge)[0], library)
                before = receipt.read_bytes()
                library.write_bytes(b"tampered")
                with self.assertRaisesRegex(ValueError, "changed"):
                    authenticate_native(elf, work, recomp, runner, bridge)
                self.assertEqual(receipt.read_bytes(), before)

    def test_explicit_launch_gate_and_command(self):
        for options in (["--execute"], ["--bridge", "bridge"], ["--window"],
                        ["--max-dispatches", "3"]):
            with patch.object(sys, "argv", ["prepare", "game.elf", "--group", "test", *options]):
                with self.assertRaises(SystemExit) as result:
                    main()
                self.assertEqual(result.exception.code, 1)
        stage = Path("stage")
        command = patch_jit_command("runner", "original.elf", "base.dll", stage, "disc", 2048, True)
        self.assertEqual(command[:3], ["runner", "original.elf", "base.dll"])
        self.assertIn(f"--patch-vsync-plan={stage / 'vsync.txt'}", command)
        self.assertIn(f"--patch-vsync-jit={stage}", command)
        self.assertIn("--gs-webgpu-window", command)
        self.assertIn("--memcard-discard-writes", command)
        self.assertFalse(any("patch-vsync-library" in arg for arg in command))
        for count in (0, 0x100000000):
            with self.assertRaisesRegex(ValueError, "dispatch limit"):
                patch_jit_command("runner", "original.elf", "base.dll", stage, "disc", count)


if __name__ == "__main__":
    unittest.main()
