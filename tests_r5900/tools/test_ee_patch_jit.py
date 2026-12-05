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

    def test_independent_live_group_partition(self):
        from prepare_ee_patch_jit import live_group_plan

        def word(pc, old=0x26100001, new=0x26100002):
            return {"address": hex(pc), "old_word": hex(old), "new_word": hex(new)}

        def owner(pc, words, additions=()):
            return {"entry": pc, "original_owner": pc, "new_blocks": list(additions),
                    "words": [(address, 0) for address in words]}

        a, b, fixed = word(0x1004), word(0x2004), word(0x3004, 0x08000400, 0x08000401)
        rows = {"a": [a], "b": [b], "fixed": [fixed]}
        receipt = {"writes": [a, b, fixed]}
        records = [owner(0x1000, [0x1004]), owner(0x2000, [0x2004]),
                   owner(0x3000, [0x3004], [0x3008])]
        plan, status = live_group_plan(rows, {"ram": [0x4000]}, receipt, records)
        self.assertEqual(status["allowed"], 7)
        self.assertEqual([row["bit"] for row in status["groups"]], [1, 2, 0, 4])
        self.assertEqual(plan, b"EE_PATCH_GROUPS_V1\n7\n2\n4100 1\n8196 2\n1\n16384 4\n")
        shared = [owner(0x1000, [0x1004, 0x2004]), records[2]]
        _, status = live_group_plan(rows, {"ram": [0x4000]}, receipt, shared)
        self.assertEqual([row["bit"] for row in status["groups"]], [0, 0, 0, 1])
        rows["b"].append(a)
        _, status = live_group_plan(rows, {}, receipt, records)
        self.assertEqual(status["allowed"], 0)
        with self.assertRaisesRegex(ValueError, "cover"):
            live_group_plan(rows, {}, receipt, records[:1])
        command = patch_jit_command("runner", "original", "library", Path("stage"),
                                    "disc", 128, live_control_kind="groups",
                                    live_control_dir=Path("session"))
        self.assertIn("--patch-live-group-control=session", command)

    def test_sparse_overlay_partition(self):
        from ee_patch_aot_overlay import overlay_inventory
        first = {"entry": 0x1000, "words": [(0x1000, 1)], "blocks": [0x1000],
                 "ir_sha256": "a" * 64}
        paired = {"entry": 0x2000, "words": [(0x2000, 2)], "blocks": [0x2000],
                  "ir_sha256": "b" * 64,
                  "original_pair": {"words": [(0x2000, 1)], "blocks": [0x2000],
                                    "ir_sha256": "c" * 64}}
        arms = overlay_inventory([first, paired])
        self.assertEqual([r["entry"] for r in arms["projected"]], [0x1000, 0x2000])
        self.assertEqual([r["entry"] for r in arms["original"]], [0x2000])
        self.assertEqual(arms["original"][0]["source"], "original-00002000/module.ll")
        self.assertEqual(arms["projected"][1]["source"], "owner-00002000/module.ll")
        for records in ([first, first], [paired, first],
                        [first, dict(paired, blocks=[0x1000, 0x2000],
                                     words=[(0x1000, 1), (0x2000, 2)],
                                     original_pair=None)],
                        [first, dict(paired, original_pair=dict(paired["original_pair"], blocks=[]))]):
            with self.assertRaises(ValueError):
                overlay_inventory(records)
        command = patch_jit_command("runner", "original", "library", Path("stage"),
                                    "disc", 128, overlay=Path("native-overlay"))
        self.assertIn("--patch-aot-overlay=native-overlay", command)
        for args in (["--use-overlay"],
                     ["--use-overlay", "--execute", "--cache-stage", "--allow-injected"],
                     ["--use-overlay", "--execute", "--cache-stage", "--cache-native"],
                     ["--use-overlay", "--execute", "--cache-stage", "--bridge", "bridge.dll"],
                     ["--build-overlay"],
                     ["--build-overlay", "--cache-stage", "--execute"],
                     ["--build-overlay", "--cache-stage", "--data-group", "ram"],
                     ["--overlay-opt", "2"]):
            with patch.object(sys, "argv", ["prepare", "game.elf", "--group", "test", *args]):
                with self.assertRaises(SystemExit) as result:
                    main()
                self.assertEqual(result.exception.code, 1)

    def test_internal_instruction_selects_owner(self):
        result = replacement_owners(self.meta, self.receipt)
        self.assertEqual([entry[0]["vaddr"] for entry in result], ["0x1000"])

    def test_all_instruction_owners(self):
        other = self.meta["functions"][1]
        other["owned_instruction_pcs"].append("0x1004")
        other["insn_count"] += 1
        self.assertEqual(len(replacement_owners(self.meta, self.receipt)), 2)

    def test_boot_owner_phases_and_restart(self):
        from prepare_ee_patch_jit import certify_boot_owners, certify_toggle_fields, live_group_plan
        boot = dict(self.receipt["writes"][0], timing=0, old_word="0x26100001",
                    new_word="0x26100002")
        sync = dict(boot, timing=1, address="0x2004")
        receipt = {"writes": [boot, sync]}
        self.assertEqual(len(replacement_owners(self.meta, receipt)), 2)
        a = {"entry": 0x1000, "original_owner": 0x1000, "new_blocks": [],
             "words": [(0x1004, 0)]}
        b = {"entry": 0x2000, "original_owner": 0x2000, "new_blocks": [],
             "words": [(0x2004, 0)]}
        certify_boot_owners(receipt, [a, b])
        with self.assertRaisesRegex(ValueError, "share a compiled owner"):
            certify_boot_owners(receipt, [dict(a, words=a["words"] + b["words"])])
        with self.assertRaisesRegex(ValueError, "unchanged dispatch"):
            certify_boot_owners(receipt, [dict(a, new_blocks=[0x1008]), b])
        with self.assertRaisesRegex(ValueError, "restart"):
            certify_toggle_fields([2], receipt, [a, b])
        _, status = live_group_plan({"boot": [boot], "sync": [sync]}, {}, receipt, [a, b])
        self.assertEqual([group["bit"] for group in status["groups"]], [0, 1])
        self.assertEqual(status["groups"][0]["reason"], "Boot patch requires restart")

    def test_shared_dispatch_refused(self):
        other = self.meta["functions"][1]
        other["owned_instruction_pcs"].append("0x1000")
        other["block_pcs"].append("0x1000")
        other["insn_count"] += 1
        with self.assertRaisesRegex(ValueError, "shared dispatch"):
            replacement_owners(self.meta, self.receipt)

    def test_unowned_or_unsupported_refused(self):
        for update in ({"address": "0x3000"}, {"timing": 2},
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

    def test_injected_trampoline_and_wrapper_certificates(self):
        from prepare_ee_patch_jit import (certify_replacement, certify_wrapper,
                                          owner_inventory, wrapper_candidates)
        metadata = {"function_count": 3, "functions": [
            function(0x1000, [0x1000, 0x1004, 0x1008, 0x100c], [0x1000]),
            function(0x2000, [0x2000, 0x2004, 0x2008], [0x2000]),
            function(0x3000, [0x3000, 0x3004, 0x3008], [0x3000])]}
        inventory = owner_inventory(metadata)
        def jump(pc, op=2):
            return (op << 26) | (pc >> 2)
        def row(pc, old, new):
            return {"address": hex(pc), "old_word": hex(old), "new_word": hex(new),
                    "timing": 1, "status": "file_backed", "executable": True}
        entries = [
            row(0x1000, 0x26100001, jump(0x4000)),
            row(0x4000, 0, 0x26100001), row(0x4004, 0, 0x26100001),
            row(0x4008, 0, jump(0x1008)), row(0x400c, 0, 0),
            row(0x2000, jump(0x3000, 3), jump(0x5000, 3)),
            row(0x5000, 0, 0x26100002), row(0x5004, 0, jump(0x3000)),
            row(0x5008, 0, 0)]
        rows = {int(item["address"], 0): item for item in entries}
        changed = {pc for pc, item in rows.items() if item["old_word"] != item["new_word"]}
        receipt = {"writes": entries}
        with self.assertRaisesRegex(ValueError, "unowned"):
            replacement_owners(metadata, receipt)
        selected = replacement_owners(metadata, receipt, allow_injected=True)
        self.assertEqual([int(fn["vaddr"], 0) for fn, _, _ in selected], [0x1000, 0x2000])
        self.assertEqual(wrapper_candidates(rows, inventory, changed), {0x5000: 0x3000})
        sprite_words = set(range(0x1000, 0x1010, 4))
        sprite = {"words": [(pc, 0) for pc in sorted(sprite_words | set(range(0x4000, 0x4010, 4)))],
                  "blocks": [0x1000, 0x1008, 0x4000]}
        self.assertEqual(certify_replacement(0x1000, sprite, sprite_words, {0x1000},
                                            rows, inventory, allow_injected=True), {0x1008, 0x4000})
        wrapper = {"words": [(pc, 0) for pc in (0x3000, 0x3004, 0x3008, 0x5000, 0x5004, 0x5008)],
                   "blocks": [0x3000, 0x5000]}
        self.assertEqual(certify_wrapper(wrapper, 0x5000, 0x3000, rows, inventory), {0x5000})
        # Missing original block, extra AOT ownership, nonzero code cave,
        # and incorrect tail are all refused rather than silently shadowed.
        broken = dict(sprite, blocks=[0x1008, 0x4000])
        with self.assertRaisesRegex(ValueError, "loses"):
            certify_replacement(0x1000, broken, sprite_words, {0x1000}, rows, inventory,
                                allow_injected=True)
        broken = dict(wrapper, blocks=[0x5000])
        with self.assertRaisesRegex(ValueError, "complete original"):
            certify_wrapper(broken, 0x5000, 0x3000, rows, inventory)
        modified = copy.deepcopy(rows)
        modified[0x5004]["new_word"] = hex(jump(0x2000))
        with self.assertRaisesRegex(ValueError, "J tail"):
            certify_wrapper(wrapper, 0x5000, 0x3000, modified, inventory)
        modified = copy.deepcopy(receipt)
        modified["writes"][1]["old_word"] = "0x1"
        with self.assertRaisesRegex(ValueError, "unowned"):
            replacement_owners(metadata, modified, allow_injected=True)

    def test_structural_split_and_borrowed_trampoline(self):
        from ee_patch_structure import certify_split_record
        from prepare_ee_patch_jit import (owner_inventory, certify_replacement,
                                          patch_reserved_words)
        inventory = owner_inventory({"function_count": 2, "functions": [
            function(0x1000, [0x1000, 0x1004, 0x1008, 0x100c], [0x1000]),
            function(0x2000, list(range(0x2000, 0x2020, 4)), [0x2000, 0x2010])]})
        structure = {"owner": 0x2000, "roots": {0x2000: {0x2000, 0x2004},
                                               0x2008: {0x2008, 0x200c}},
                     "hook_owner": 0x1000, "hook_pc": 0x1000,
                     "borrowed": {0x2014, 0x2018, 0x201c}, "padding": set(),
                     "original_blocks": {0x2000, 0x2010}}
        helper = {"entry": 0x2008, "words": [(0x2008, 1), (0x200c, 2)],
                  "blocks": [0x2008]}
        self.assertEqual(certify_split_record(helper, 0x2008, structure, inventory), {0x2008})
        with self.assertRaisesRegex(ValueError, "coverage differs"):
            certify_split_record(dict(helper, words=helper["words"] + [(0x2010, 0)]),
                                 0x2008, structure, inventory)
        def row(old, new):
            return {"old_word": hex(old), "new_word": hex(new), "timing": 1}
        rows = {0x1000: row(0x3c044380, 0x08000805),
                0x2014: row(1, 0x3c044380), 0x2018: row(2, 0x08000402),
                0x201c: row(3, 0)}
        original = {0x1000, 0x1004, 0x1008, 0x100c}
        record = {"words": [(pc, 0) for pc in sorted(original | structure["borrowed"])],
                  "blocks": [0x1000, 0x1008, 0x2014]}
        self.assertEqual(certify_replacement(0x1000, record, original, {0x1000},
                                             rows, inventory, allow_injected=True,
                                             structure=structure), {0x1008, 0x2014})
        with self.assertRaisesRegex(ValueError, "zero span"):
            certify_replacement(0x1000, record, original, {0x1000},
                                rows, inventory, allow_injected=True)
        self.assertEqual(patch_reserved_words([dict(helper, retired_blocks=[0x2010],
                                                     retired_padding=[0x201c])]),
                         {0x2008, 0x200c, 0x2010, 0x201c})

    def test_certified_file_backed_data(self):
        from prepare_ee_patch_jit import (certified_file_data, owner_inventory,
                                          known_file_data_words)
        retail_sha256 = "1b213a85a2c305dc0f893c007a502c93e0851d1bb7db6164f9e0b72adb074a16"
        known_words = known_file_data_words(retail_sha256)
        self.assertEqual(len(known_words), 59)
        inventory = owner_inventory({"function_count": 1, "functions": [
            function(0x1000, [0x1000, 0x1004], [0x1000])]})
        pc = 0x004FD410
        receipt = {"original_elf": {"sha256": retail_sha256},
                   "writes": [{"address": hex(pc), "timing": 1, "status": "file_backed",
                               "executable": True, "old_word": hex(known_words[pc]),
                               "new_word": "0x0166FFD0"}],
                   "executable_spans": [{"address": hex(pc), "byte_mask": "0xffffffff"}]}
        self.assertEqual(certified_file_data(receipt, inventory), {pc})
        changed = copy.deepcopy(receipt)
        changed["original_elf"]["sha256"] = "a" * 64
        self.assertEqual(certified_file_data(changed, inventory), set())
        changed = copy.deepcopy(receipt)
        changed["writes"][0]["timing"] = 0
        with self.assertRaisesRegex(ValueError, "identity or code ownership"):
            certified_file_data(changed, inventory)
        changed = copy.deepcopy(receipt)
        changed["writes"][0]["old_word"] = "0x0"
        with self.assertRaisesRegex(ValueError, "identity or code ownership"):
            certified_file_data(changed, inventory)
        owned = owner_inventory({"function_count": 1, "functions": [
            function(pc, [pc], [pc])]})
        with self.assertRaisesRegex(ValueError, "identity or code ownership"):
            certified_file_data(receipt, owned)

    def test_shared_conditional_font_wrapper(self):
        from prepare_ee_patch_jit import certify_wrapper, owner_inventory, wrapper_candidates
        inventory = owner_inventory({"function_count": 3, "functions": [
            function(0x2000, [0x2000, 0x2020], [0x2000]),
            function(0x3000, [0x3000, 0x3004, 0x3008], [0x3000]),
            function(0x6000, [0x6000, 0x6004, 0x6008], [0x6000])]})
        entry = 0x5000
        jump = lambda pc, op=2: (op << 26) | (pc >> 2)
        def row(pc, old, new):
            return {"address": hex(pc), "old_word": hex(old), "new_word": hex(new),
                    "timing": 1, "status": "file_backed", "executable": True}
        prefix = [0x2401000f, 0x00a10018, 0x00061100, 0x00461023,
                  0x00002812, 0x00052903, 0x2401000e, 0x0041001a,
                  0x33e20020, 0x14400004, 0x00003012, 0x24a50050,
                  jump(0x3000), 0, jump(0x6000), 0]
        rows = {entry + 4*i: row(entry + 4*i, 0, word) for i, word in enumerate(prefix)}
        rows[0x2000] = row(0x2000, jump(0x3000, 3), jump(entry, 3))
        rows[0x2020] = row(0x2020, jump(0x6000, 3), jump(entry, 3))
        calls = wrapper_candidates(rows, inventory, set(rows))
        self.assertEqual(calls, {entry: ((0x2000, 0x3000), (0x2020, 0x6000))})
        extra = set(range(entry, entry + 4*len(prefix), 4))
        original = {0x3000, 0x3004, 0x3008, 0x6000, 0x6004, 0x6008}
        blocks = {entry, entry + 44, entry + 56}
        record = {"words": [(pc, 0) for pc in sorted(extra | original)],
                  "blocks": sorted(blocks | {0x3000, 0x6000})}
        self.assertEqual(certify_wrapper(record, entry, calls[entry], rows, inventory), blocks)
        changed = copy.deepcopy(rows)
        changed[entry + 32]["new_word"] = hex(0x33e20010)
        with self.assertRaisesRegex(ValueError, "wrong original callee"):
            certify_wrapper(record, entry, calls[entry], changed, inventory)
        changed = copy.deepcopy(rows)
        changed[entry + 36]["new_word"] = hex(0x1440ffff)
        with self.assertRaisesRegex(ValueError, "forward branch"):
            certify_wrapper(record, entry, calls[entry], changed, inventory)
        changed = copy.deepcopy(rows)
        changed[entry + 40]["old_word"] = "0x1"
        with self.assertRaisesRegex(ValueError, "zero span"):
            certify_wrapper(record, entry, calls[entry], changed, inventory)
        with self.assertRaisesRegex(ValueError, "dispatch coverage"):
            certify_wrapper(dict(record, blocks=[entry, 0x3000, 0x6000]),
                            entry, calls[entry], rows, inventory)

    def test_indirect_entry_evidence_is_bounded_and_ownership_aware(self):
        import struct
        from common.elf_patch_projection import LoadSegment
        from probe_ee_patch_jit import indirect_entry_evidence
        # LUI t0,0x0041; ADDIU t1,t0,-0x1bb4 -> 0x0040e44c.
        # Second materialization uses ORI. Raw pointers in an owned
        # instruction must not be treated as table evidence.
        words = [0x3c080041, 0x2509e44c, 0x3c080040, 0x350ae450,
                 0x0040e44c, 0x0040e44c, 0x0040e450, 0x0040e648]
        data = struct.pack("<8I", *words)
        segments = [LoadSegment(0, 0, 0x1000, 24, 24, 5),
                    LoadSegment(1, 24, 0x2000, 8, 8, 4)]
        owners = {0x1000: {0x1000}, 0x1004: {0x1000},
                  0x1008: {0x1008}, 0x100c: {0x1008},
                  0x1010: {0x1008}}
        result = indirect_entry_evidence(data, segments, 0x40e44c, 0x40e644, owners)
        self.assertEqual(set(result), {0x40e44c, 0x40e450})
        self.assertEqual(result[0x40e44c]["materialized_sources"],
                         [{"lui": 0x1000, "consumer": 0x1004,
                           "operation": "addiu", "owners": [0x1000]}])
        self.assertEqual(result[0x40e44c]["pointer_sources"],
                         [{"address": 0x1014, "executable_segment": True}])
        self.assertEqual(result[0x40e450]["pointer_sources"],
                         [{"address": 0x2000, "executable_segment": False}])
        self.assertEqual(result[0x40e450]["materialized_sources"][0]["operation"], "ori")
        owners[0x1004] = {0x3000}
        result = indirect_entry_evidence(data, segments, 0x40e44c, 0x40e644, owners)
        self.assertEqual(result[0x40e44c]["materialized_sources"], [])

    def test_guarded_table_reuses_predicate_without_losing_index(self):
        import struct
        from common.elf_patch_projection import LoadSegment
        from prepare_ee_patch_jit import owner_inventory
        from probe_ee_patch_jit import bounded_absolute_tables
        code = [0x2c430002, 0x1060000a, 0x0080802d, 0x3c030000,
                0x00021080, 0x24632000, 0x00431021, 0x8c420000,
                0x00400008, 0]
        data = bytearray(0x68)
        struct.pack_into("<10I", data, 0, *code)
        struct.pack_into("<2I", data, 0x60, 0x1040, 0x1048)
        segments = [LoadSegment(0, 0, 0x1000, 0x60, 0x60, 5),
                    LoadSegment(1, 0x60, 0x2000, 8, 8, 4)]
        words = list(range(0x1000, 0x1028, 4)) + [0x1030, 0x1034]
        metadata = {"function_count": 1, "functions": [
            function(0x1000, words, [0x1000, 0x100c, 0x1030])]}
        inventory = owner_inventory(metadata)
        tables = bounded_absolute_tables(data, segments, 0x1000, inventory)
        self.assertEqual(len(tables), 1)
        table = tables[0]
        self.assertTrue(table["predicate_reused_as_base"])
        self.assertEqual(table["dispatch"], 0x1020)
        self.assertEqual(table["table"], 0x2000)
        self.assertEqual(table["slots"], [(0x2000, 0x1040), (0x2004, 0x1048)])
        self.assertEqual(table["unowned_targets"], [0x1040, 0x1048])
        for offset, value in ((0, 0x2c430003), (4, 0x1460000a),
                              (8, 0x0080102d), (32, 0x00600008),
                              (0x64, 0x1049)):
            altered = bytearray(data)
            struct.pack_into("<I", altered, offset, value)
            self.assertEqual(bounded_absolute_tables(altered, segments, 0x1000, inventory), [])
        inventory[2][0x1010] = {0x1000, 0x3000}
        self.assertEqual(bounded_absolute_tables(data, segments, 0x1000, inventory), [])

    def test_select_table_by_lifted_coverage_not_proximity(self):
        from prepare_ee_patch_jit import select_covering_table
        nearby = {"guard": 0x1000, "unowned_targets": [0x3000]}
        covering = {"guard": 0x2000, "unowned_targets": [0x3100, 0x3200]}
        missing = {0x3300, 0x3304}
        lifts = {
            0x3000: {"entry": 0x3000, "blocks": [0x3000], "words": [(0x3000, 0)]},
            0x3100: {"entry": 0x3100, "blocks": [0x3100],
                     "words": [(0x3100, 0), (0x3300, 1)]},
            0x3200: {"entry": 0x3200, "blocks": [0x3200],
                     "words": [(0x3200, 0), (0x3304, 2)]},
        }
        lift = lifts.__getitem__
        self.assertIs(select_covering_table([nearby, covering], missing, lift), covering)
        self.assertIs(select_covering_table([covering, nearby], missing, lift), covering)
        with self.assertRaisesRegex(ValueError, "1 candidates, 0 covering"):
            select_covering_table([nearby], missing, lift)
        with self.assertRaisesRegex(ValueError, "complete original coverage"):
            select_covering_table([covering], missing | {0x3308}, lift)
        lifts[0x3000]["words"].append((0x3300, 1))
        with self.assertRaisesRegex(ValueError, "2 candidates, 2 covering"):
            select_covering_table([nearby, covering], missing, lift)
        with self.assertRaisesRegex(ValueError, "probe budget"):
            select_covering_table([nearby] * 17, missing, lift)
        lifts[0x3000]["blocks"] = []
        with self.assertRaisesRegex(ValueError, "invalid original table case"):
            select_covering_table([nearby, covering], missing, lift)

    def test_paired_case_certificate_refuses_ownership_or_word_drift(self):
        from prepare_ee_patch_jit import certify_case_pair, owner_inventory
        metadata = {"function_count": 2, "functions": [
            function(0x1000, [0x1000, 0x1004], [0x1000]),
            function(0x2000, [0x2000, 0x2004], [0x2000])]}
        inventory = owner_inventory(metadata)
        a = {"entry": 0x3000, "words": [(0x1000, 8), (0x3000, 0x26100001)],
             "blocks": [0x1000, 0x3000]}
        b = dict(a, words=[(0x1000, 8), (0x3000, 0x26100002)])
        rows = {0x3000: {"old_word": "0x26100001", "new_word": "0x26100002"}}
        self.assertEqual(certify_case_pair(a, b, 0x1000, {0x3000}, rows, inventory),
                         ({0x3000}, {0x3000}))
        self.assertEqual(certify_case_pair(a, a, 0x1000, {0x3000}, rows, inventory),
                         ({0x3000}, set()))
        with self.assertRaisesRegex(ValueError, "CFG"):
            certify_case_pair(a, dict(b, blocks=[0x3000]), 0x1000, {0x3000}, rows, inventory)
        with self.assertRaisesRegex(ValueError, "unrelated AOT"):
            certify_case_pair(a, b, 0x2000, {0x3000}, rows, inventory)
        with self.assertRaisesRegex(ValueError, "identity"):
            certify_case_pair(a, dict(b, words=[(0x1000, 8), (0x3000, 3)]),
                              0x1000, {0x3000}, rows, inventory)
        with self.assertRaisesRegex(ValueError, "changed owned"):
            certify_case_pair(a, dict(b, words=[(0x1000, 9), (0x3000, 0x26100002)]),
                              0x1000, {0x1000, 0x3000}, rows, inventory)

    def test_idle_skip_requires_explicit_execution(self):
        with patch.object(sys, "argv", ["prepare", "game.elf", "--group", "test", "--idle-skip"]):
            with self.assertRaises(SystemExit) as result:
                main()
            self.assertEqual(result.exception.code, 1)

    def test_native_cache_requires_explicit_cached_execution(self):
        for args in (["--cache-native"], ["--cache-native", "--cache-stage"],
                     ["--cache-native", "--execute"]):
            with patch.object(sys, "argv", ["prepare", "game.elf", *args]):
                with self.assertRaises(SystemExit) as result:
                    main()
                self.assertEqual(result.exception.code, 1)

    def test_content_addressed_stage_roundtrip_and_refusal(self):
        from prepare_ee_patch_jit import (json_digest, publish_stage_cache,
                                          restore_stage_cache, stage_cache_identity)
        with TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            stage = root / "stage"
            stage.mkdir()
            files = {"inventory.txt": b"EE_PATCH_JIT_V3\n1\n4096 0 1 4096 1\n",
                     "vsync.txt": b"vsync", "owner-00001000/plan.txt": b"new plan",
                     "owner-00001000/module.ll": b"new IR",
                     "original-00001000/plan.txt": b"old plan",
                     "original-00001000/module.ll": b"old IR"}
            for name, data in files.items():
                path = stage / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
            (stage / "projected.elf").write_bytes(b"must not persist")
            (stage / "owner-00001000/accepted.txt").write_text("4096", encoding="ascii")
            digest = lambda name: hashlib.sha256(files[name]).hexdigest()
            records = [{"entry": 0x1000, "plan_sha256": digest("owner-00001000/plan.txt"),
                        "ir_sha256": digest("owner-00001000/module.ll"),
                        "original_pair": {"plan_sha256": digest("original-00001000/plan.txt"),
                                          "ir_sha256": digest("original-00001000/module.ll")}}]
            inputs = stage_cache_identity(self.receipt, self.meta, {}, {}, "recomp",
                                          allow_injected=True, allow_jump_tables=True)
            other = stage_cache_identity(self.receipt, self.meta, {}, {}, "recomp",
                                         allow_injected=True, allow_jump_tables=False)
            self.assertNotEqual(json_digest(inputs), json_digest(other))
            cache = root / "cache" / json_digest(inputs)
            self.assertIsNone(restore_stage_cache(cache, root / "absent", inputs))
            publish_stage_cache(cache, stage, inputs, records)
            self.assertEqual({p.relative_to(cache).as_posix() for p in cache.rglob("*") if p.is_file()},
                             set(files) | {"manifest.json"})
            restored = root / "restored"
            self.assertEqual(restore_stage_cache(cache, restored, inputs), records)
            self.assertEqual({p.relative_to(restored).as_posix(): p.read_bytes()
                              for p in restored.rglob("*") if p.is_file()}, files)
            with self.assertRaisesRegex(ValueError, "identity differs"):
                restore_stage_cache(cache, root / "wrong", other)
            with self.assertRaisesRegex(ValueError, "publication collision"):
                publish_stage_cache(cache, stage, inputs, records)
            (restored / "original-00001000/module.ll").write_bytes(b"private mutation")
            self.assertEqual((cache / "original-00001000/module.ll").read_bytes(),
                             files["original-00001000/module.ll"])
            (cache / "original-00001000/module.ll").write_bytes(b"corrupt")
            with self.assertRaisesRegex(ValueError, "staged patch owner changed"):
                restore_stage_cache(cache, root / "corrupt", inputs)

    def test_cache_dependency_scope_and_native_object_namespace(self):
        from prepare_ee_patch_jit import stage_cache_identity, native_object_cache_key, STAGE_TOOLING
        self.assertNotIn("tools_r5900/launch_ps2_gui.py", STAGE_TOOLING)
        self.assertNotIn("tools_r5900/launch_ps2_gui_patch.py", STAGE_TOOLING)
        self.assertNotIn("tools_r5900/replay_ps2_patch_optimization.py", STAGE_TOOLING)
        self.assertIn("tools_r5900/ee_live_jit.py", STAGE_TOOLING)
        self.assertIn("common/elf_patch_projection.py", STAGE_TOOLING)
        with patch("prepare_ee_patch_jit.shared_ir.digest", return_value="same") as digest:
            original = stage_cache_identity(self.receipt, self.meta, {}, {}, "recomp",
                                            allow_injected=True, allow_jump_tables=True)
            self.assertEqual(set(original["tooling"]), set(STAGE_TOOLING))
            self.assertEqual(digest.call_count, len(STAGE_TOOLING))
        with patch("prepare_ee_patch_jit.shared_ir.digest",
                   side_effect=lambda path: "changed" if path.name == "ee_live_jit.py" else "same"):
            changed = stage_cache_identity(self.receipt, self.meta, {}, {}, "recomp",
                                           allow_injected=True, allow_jump_tables=True)
        self.assertNotEqual(original, changed)
        native = {"runner_sha256": "runner", "bridge_sha256": "bridge"}
        self.assertEqual(native_object_cache_key(native), native_object_cache_key(dict(native)))
        self.assertNotEqual(native_object_cache_key(native),
                            native_object_cache_key(dict(native, bridge_sha256="other")))

    def test_raw_owner_lift_reuse_and_integrity(self):
        import struct
        from prepare_ee_patch_jit import c_patch_lift_cache, restrict_plan
        from ee_jit_discovery import DiscoveryJournal
        with TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            elf = root / "game.elf"
            image = bytearray(0x10c)
            image[:6] = b"\x7fELF\x01\x01"
            struct.pack_into("<H", image, 18, 8)
            struct.pack_into("<I", image, 28, 52)
            struct.pack_into("<HH", image, 42, 32, 1)
            struct.pack_into("<8I", image, 52, 1, 0x100, 0x1000, 0x1000, 12, 12, 5, 4)
            elf.write_bytes(image)
            journal = DiscoveryJournal(root / "unused.json", elf, {})
            inputs = {"ir_sources": {}, "recompiler": "recomp", "tooling": {}}

            def fake_lift(folder, *args):
                folder.mkdir()
                ir = folder / "module.ll"
                ir.write_bytes(b"test IR")
                record = {"entry": 0x1000, "words": [(0x1000, 0), (0x1004, 0)],
                          "blocks": [0x1000, 0x1004], "plan": folder / "plan.txt",
                          "ir_sha256": hashlib.sha256(ir.read_bytes()).hexdigest()}
                restrict_plan(record, {0x1000, 0x1004})
                return record

            def lift(cache, name, reader=journal):
                return cache.lift(root / name, 0x1000, root / "recomp", elf,
                                  root / "unused-metadata.json", set(), reader, None, None)

            cold = c_patch_lift_cache(root / "cache", root / "scratch", inputs)
            with patch("prepare_ee_patch_jit.stage_miss", side_effect=fake_lift) as emit:
                first = lift(cold, "first")
                restrict_plan(first, {0x1000})
                self.assertFalse((root / "cache").exists())
                cold.publish()
                warm = c_patch_lift_cache(root / "cache", root / "scratch2", inputs)
                second = lift(warm, "second")
                self.assertEqual(second["blocks"], [0x1000, 0x1004])
                self.assertEqual((warm.hits, warm.misses), (1, 0))
                self.assertEqual(emit.call_count, 1)

                # Even a change outside the recorded owner must invalidate
                # the lift; discovery may depend on that part of the ELF.
                image[-1] = 1
                elf.write_bytes(image)
                changed = DiscoveryJournal(root / "unused.json", elf, {})
                lift(warm, "different-image", changed)
                self.assertEqual((warm.hits, warm.misses), (1, 1))
                self.assertEqual(emit.call_count, 2)
                image[-1] = 0
                elf.write_bytes(image)
                entry = next((root / "cache").iterdir())
                (entry / "module.ll").write_bytes(b"corrupt")
                with self.assertRaisesRegex(ValueError, "file hashes differ"):
                    lift(warm, "corrupt")
                self.assertEqual(emit.call_count, 2)

    def test_live_discovery_input_identity(self):
        from prepare_ee_patch_jit import discovery_input_hashes
        with TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            required, optional = root / "required", root / "optional"
            required.write_bytes(b"original")
            baseline = discovery_input_hashes((required,), (optional,))
            self.assertIsNone(baseline[str(optional)])
            optional.write_bytes(b"cache")
            self.assertNotEqual(discovery_input_hashes((required,), (optional,)), baseline)
            optional.unlink()
            required.write_bytes(b"modified")
            self.assertNotEqual(discovery_input_hashes((required,), (optional,)), baseline)
            required.unlink()
            with self.assertRaisesRegex(ValueError, "missing or redirected"):
                discovery_input_hashes((required,), (optional,))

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

    def test_combined_ram_plan_refuses_file_backed_and_staged_words(self):
        from prepare_ee_patch_jit import combined_data_plan
        from common.ps2_patches import parse_pnach
        from test_ee_patch_vsync import make_elf
        with TemporaryDirectory() as temporary:
            elf = Path(temporary) / "fixture.elf"
            make_elf(elf, 1)
            data = elf.read_bytes()
        metadata = {"function_count": 1, "functions": [
            function(0x100040, [0x100040, 0x100044, 0x100048], [0x100040])]}
        metadata["functions"][0]["ir_path"] = "ee_fn_00100040.ll"
        patch_file = parse_pnach(
            b"[code]\npatch=1,EE,20100040,extended,26100002\n"
            b"[ram]\npatch=1,EE,20100080,extended,12345678\n"
            b"[file]\npatch=1,EE,20100044,extended,00000000\n"
            b"[overlap]\npatch=1,EE,20100040,extended,00000000\n"
            b"[mixed]\npatch=1,EE,20100040,extended,26100002\n"
            b"patch=1,EE,20100080,extended,12345678\n")
        self.assertEqual(combined_data_plan(data, patch_file, ["mixed"], [], metadata, [],
                                            partition_mixed=True),
                         b"ps2-data-vsync-v1\n1\n00100080 4 12345678\n")
        with self.assertRaisesRegex(ValueError, "staged executable"):
            combined_data_plan(data, patch_file, ["mixed"], [], metadata,
                               [{"words": [(0x100080, 0)]}], partition_mixed=True)
        self.assertEqual(combined_data_plan(data, patch_file, ["code"], ["ram"], metadata, []),
                         b"ps2-data-vsync-v1\n1\n00100080 4 12345678\n")
        with self.assertRaisesRegex(ValueError, "unsafe RAM-only"):
            combined_data_plan(data, patch_file, ["code"], ["file"], metadata, [])
        with self.assertRaisesRegex(ValueError, "overlapping"):
            combined_data_plan(data, patch_file, ["code"], ["overlap"], metadata, [])
        with self.assertRaisesRegex(ValueError, "staged executable"):
            combined_data_plan(data, patch_file, ["code"], ["ram"], metadata,
                               [{"words": [], "original_pair": {"words": [(0x100080, 0)]}}])
        self.assertIn("--patch-data-vsync-plan=data.txt",
                      patch_jit_command("runner", "original", "library", Path("stage"),
                                        "disc", 128, data_plan=Path("data.txt")))

    def test_unacknowledged_discovery_retains_runner_exit(self):
        from prepare_ee_patch_jit import require_acknowledged_discoveries
        require_acknowledged_discoveries({}, 4)
        pending = {2: {"entry": 0x408e98}}
        with self.assertRaisesRegex(ValueError,
                                    r"runner_exit=3221225477 \(0xc0000005\); request=2 pc=0x00408e98"):
            require_acknowledged_discoveries(pending, 3221225477)
        with self.assertRaisesRegex(ValueError,
                                    r"runner_exit=-11 \(0xfffffff5\); request=2 pc=0x00408e98"):
            require_acknowledged_discoveries(pending, -11)
        self.assertEqual(pending, {2: {"entry": 0x408e98}})

    def test_ordinary_discovery_reserves_both_patch_arms(self):
        from prepare_ee_patch_jit import ordinary_discovery_record, patch_reserved_words
        reserved = patch_reserved_words([{"words": [(0x1000, 0)], "original_pair": {
            "words": [(0x1004, 1)]}}])
        self.assertEqual(reserved, {0x1000, 0x1004})
        record = {"words": [(0x2000, 0)], "blocks": [0x2000]}
        self.assertIs(ordinary_discovery_record(record, reserved), record)
        for pc in reserved:
            with self.assertRaisesRegex(ValueError, "reserved patch"):
                ordinary_discovery_record(dict(record, words=[(pc, 0)]), reserved)
            with self.assertRaisesRegex(ValueError, "reserved patch"):
                ordinary_discovery_record(dict(record, blocks=[pc]), reserved)
        for args in (["--discover-misses", "1"], ["--discover-misses", "129", "--execute"]):
            with patch.object(sys, "argv", ["prepare", "game.elf", "--group", "test", *args]):
                with self.assertRaises(SystemExit) as result:
                    main()
                self.assertEqual(result.exception.code, 1)

    def test_ram_toggle_schedule(self):
        from prepare_ee_patch_jit import certify_toggle_fields
        certify_toggle_fields([2, 3], {"writes": []}, [])
        command = patch_jit_command("runner", "original", "library", Path("stage"),
                                    "disc", 128, data_plan=Path("data.txt"),
                                    data_toggle_fields=[2, 3])
        self.assertIn("--patch-data-toggle-field=2", command)
        self.assertIn("--patch-data-toggle-field=3", command)
        self.assertFalse(any(arg.startswith("--patch-jit-toggle-field=") for arg in command))
        for args in (["--data-toggle-field", "2"],
                     ["--data-toggle-field", "2", "--execute"],
                     ["--data-toggle-field", "2", "--execute", "--data-group", "ram",
                      "--discover-misses", "1"],
                     ["--data-toggle-field", "2", "--execute", "--data-group", "ram",
                      "--toggle-field", "2"],
                     ["--data-toggle-field", "1", "--execute", "--data-group", "ram"],
                     ["--data-toggle-field", "3", "--data-toggle-field", "2",
                      "--execute", "--data-group", "ram"]):
            with patch.object(sys, "argv", ["prepare", "game.elf", "--group", "test", *args]):
                with self.assertRaises(SystemExit) as result:
                    main()
                self.assertEqual(result.exception.code, 1)

    def test_reversible_toggle_certificate(self):
        from prepare_ee_patch_jit import certify_toggle_fields
        receipt = {"writes": [{"old_word": "0x26100001", "new_word": "0x26100002"}]}
        records = [{"entry": 0x1000, "original_owner": 0x1000, "new_blocks": []}]
        certify_toggle_fields([2, 3], receipt, records)
        for fields in ([1], [3, 2], [2, 2], [0x100000000]):
            with self.assertRaisesRegex(ValueError, "toggle fields"):
                certify_toggle_fields(fields, receipt, records)
        with self.assertRaisesRegex(ValueError, "immediate-only"):
            certify_toggle_fields([2], {"writes": [{"old_word": "0x08000400",
                                                   "new_word": "0x08000401"}]}, records)
        with self.assertRaisesRegex(ValueError, "ownership"):
            certify_toggle_fields([2], receipt, [dict(records[0], new_blocks=[0x1004])])
        with self.assertRaisesRegex(ValueError, "ownership"):
            certify_toggle_fields([2], receipt, [dict(records[0], original_pair={})])
        pair = {"entry": 0x2000, "original_owner": 0, "new_blocks": [0x2000],
                "blocks": [0x2000], "words": [(0x2000, 0x26100002)],
                "original_pair": {"blocks": [0x2000], "words": [(0x2000, 0x26100001)]}}
        certify_toggle_fields([2, 3], receipt, [records[0], pair])
        for broken in (dict(pair, original_owner=0x2000), dict(pair, new_blocks=[0x2004]),
                       dict(pair, original_pair={"blocks": [0x2004], "words": pair["words"]}),
                       dict(pair, original_pair={"blocks": [0x2000], "words": [(0x2004, 0)]})):
            with self.assertRaisesRegex(ValueError, "paired ownership"):
                certify_toggle_fields([2], receipt, [broken])
        self.assertIn("--patch-jit-toggle-field=2",
                      patch_jit_command("runner", "original", "library", Path("stage"),
                                        "disc", 128, toggle_fields=[2]))
        for args in (["--toggle-field", "2"], ["--toggle-field", "2", "--execute", "--allow-injected"],
                     ["--toggle-field", "2", "--execute", "--data-group", "ram"]):
            with patch.object(sys, "argv", ["prepare", "game.elf", "--group", "test", *args]):
                with self.assertRaises(SystemExit) as result:
                    main()
                self.assertEqual(result.exception.code, 1)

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
