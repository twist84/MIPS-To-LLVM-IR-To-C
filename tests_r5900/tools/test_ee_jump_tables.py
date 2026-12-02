import unittest
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from audit_ee_jump_tables import (instruction_owner_metrics, baseline_anchor_known, match, match_store_delay_slot, target_ownership_metrics,
                                   match_indexed_offset, post_delay_indexed_offset)


class JumpTableTests(unittest.TestCase):
    def test_store_delay_slot_absolute_table_candidate(self):
        pc = 0x1000
        store = (43 << 26) | (16 << 21) | (8 << 16) | 4
        words = [0x2c410003, 0x10200020, store, 0x3c030000,
                 0x00021080, 0x24632000, 0x00621021,
                 0x8c420000, 0x00400008, 0]
        memory = {0x2000: 0x1100, 0x2004: 0x1120, 0x2008: 0x1140}
        executable = lambda addr: 0x1000 <= addr < 0x2000 and addr % 4 == 0
        self.assertIsNone(match(words, pc, memory.get, executable))
        site = match_store_delay_slot(words, pc, memory.get, executable)
        self.assertEqual(site['fallthrough'], pc + 12)
        self.assertEqual(site['dispatch'], pc + 32)
        self.assertEqual(site['delay_slot_store'], store)
        self.assertEqual(site['targets'], list(memory.values()))
        invalid = words.copy()
        invalid[2] = 0x24420001
        self.assertIsNone(
            match_store_delay_slot(invalid, pc, memory.get, executable))



    def test_baseline_anchor_requires_fallthrough_block_and_owned_jr(self):
        blocks = {0x100c: {0x1000}}
        instructions = {0x1020: {0x1000}}
        self.assertTrue(baseline_anchor_known(
            0x100c, 0x1020, blocks, instructions))
        self.assertFalse(baseline_anchor_known(
            0x100c, 0x1024, blocks, instructions))
        self.assertFalse(baseline_anchor_known(
            0x1010, 0x1020, blocks, instructions))

    def test_target_ownership_distinguishes_blocks_and_instructions(self):
        baseline_blocks = {0x1000: {0x1000}}
        production_blocks = {
            0x1000: {0x1000},
            0x2000: {0x1000},
        }
        baseline_instructions = {
            0x1000: {0x1000},
            0x1004: {0x1000},
        }
        production_instructions = {
            0x1000: {0x1000},
            0x1004: {0x1000},
            0x2000: {0x1000},
        }
        metrics = target_ownership_metrics(
            [0x1000, 0x1004, 0x2000, 0x3000],
            baseline_blocks, production_blocks,
            baseline_instructions, production_instructions)
        self.assertEqual(metrics['unique_target_count'], 4)
        self.assertEqual(metrics['baseline_block_target_count'], 1)
        self.assertEqual(metrics['production_block_target_count'], 2)
        self.assertEqual(metrics['baseline_instruction_target_count'], 2)
        self.assertEqual(metrics['production_instruction_target_count'], 3)
        self.assertEqual(
            metrics['production_instruction_targets_without_block_start'], 1)
        self.assertEqual(
            metrics['production_targets_without_instruction_owner'], 1)
        self.assertEqual(
            metrics['production_targets_without_instruction_owner_sample'],
            ['0x3000'])



    def test_instruction_owner_metrics(self):
        metadata = {'functions': [
            {'vaddr': '0x1000', 'insn_count': 2,
             'owned_instruction_pcs': ['0x1000', '0x1004']},
            {'vaddr': '0x2000', 'insn_count': 2,
             'owned_instruction_pcs': ['0x1004', '0x2000']},
        ]}
        metrics = instruction_owner_metrics(metadata)
        self.assertTrue(metrics['available'])
        self.assertEqual(metrics['unique_instruction_pcs'], 3)
        self.assertEqual(metrics['instruction_owner_assignments'], 4)
        self.assertEqual(metrics['instruction_pcs_with_multiple_function_owners'], 1)
        self.assertEqual(metrics['duplicate_instruction_owner_assignments'], 1)
        self.assertEqual(metrics['maximum_functions_per_instruction_pc'], 2)
        self.assertEqual(metrics['owner_count_histogram'], {'1': 2, '2': 1})

    def test_missing_instruction_owner_data_is_explicit(self):
        metrics = instruction_owner_metrics({'functions': [
            {'vaddr': '0x1000', 'insn_count': 1, 'block_pcs': ['0x1000']},
        ]})
        self.assertFalse(metrics['available'])
        self.assertEqual(metrics['functions_missing_instruction_pcs'], 1)
        self.assertEqual(metrics['unique_instruction_pcs'], 0)

    def test_bounded_post_delay_indexed_offset(self):
        pc = 0x1000
        shift = (3 << 16) | (5 << 11) | (2 << 6)
        add = (4 << 21) | (5 << 16) | (4 << 11) | 0x21
        load = (35 << 26) | (4 << 21) | (6 << 16) | 0x2000
        words = [0x2c620003, 0x10400020, 0x8fbf0000, shift,
                 0x3c040000, add, load, (6 << 21) | 8, 0]
        memory = {0x2000: 0x1100, 0x2004: 0x1120, 0x2008: 0x1140}
        executable = lambda addr: 0x1000 <= addr < 0x2000 and addr % 4 == 0
        site = post_delay_indexed_offset(words, pc, memory.get, executable)
        self.assertEqual(site, {'guard': pc, 'fallthrough': pc + 12,
                                'dispatch': pc + 28, 'default': 0x1088,
                                'table': 0x2000, 'targets': list(memory.values())})
        safe_store_slot = words.copy()
        safe_store_slot[2] = (43 << 26) | (29 << 21) | (8 << 16)
        self.assertIsNotNone(post_delay_indexed_offset(
            safe_store_slot, pc, memory.get, executable))
        branch_likely = words.copy()
        branch_likely[1] = (20 << 26) | (2 << 21) | 0x20
        self.assertIsNotNone(post_delay_indexed_offset(
            branch_likely, pc, memory.get, executable))
        base_overwrites_predicate = words.copy()
        base_overwrites_predicate[4] = (15 << 26) | (2 << 16)
        base_overwrites_predicate[5] = (
            (2 << 21) | (5 << 16) | (2 << 11) | 0x21)
        base_overwrites_predicate[6] = (
            (35 << 26) | (2 << 21) | (6 << 16) | 0x2000)
        self.assertIsNotNone(post_delay_indexed_offset(
            base_overwrites_predicate, pc, memory.get, executable))
        bad_slot = words.copy()
        bad_slot[2] = 0x24030001  # Clobbers the bounded index before dispatch.
        self.assertIsNone(post_delay_indexed_offset(
            bad_slot, pc, memory.get, executable))
        bad_targets = dict(memory)
        bad_targets[0x2004] = 0x1121
        self.assertIsNone(post_delay_indexed_offset(
            words, pc, bad_targets.get, executable))
        bad = words.copy()
        bad[1] = 0x14400020
        self.assertIsNone(post_delay_indexed_offset(
            bad, pc, memory.get, executable))

    def test_guard_and_dependencies(self):
        # Synthetic switch, no retail addresses or instructions copied.
        pc = 0x1000
        words = [0x2c410003, 0x10200020, 0, 0x3c030000,
                 0x00021080, 0x24632000, 0x00621021,
                 0x8c420000, 0x00400008, 0]
        memory = {0x2000: 0x1100, 0x2004: 0x1120, 0x2008: 0x1140}
        executable = lambda addr: 0x1000 <= addr < 0x2000 and addr % 4 == 0
        site = match(words, pc, memory.get, executable)
        self.assertEqual(site, {'guard': pc, 'dispatch': 0x1020, 'default': 0x1088,
                                'table': 0x2000, 'targets': list(memory.values())})
        for i, bad in [(0, 0x2c410000), (1, 0x14200020), (2, 0x24420001),
                       (4, 0x00021040), (6, 0x00621025), (7, 0x8c420004),
                       (8, 0x0040f809), (9, 0x24420001)]:
            with self.subTest(index=i):
                changed = words.copy()
                changed[i] = bad
                self.assertIsNone(match(changed, pc, memory.get, executable))
        for bad in (None, 0x1101, 0x3000):
            changed = dict(memory)
            changed[0x2004] = bad
            self.assertIsNone(match(words, pc, changed.get, executable))

    def test_bounded_indexed_offset_with_delay_slot_scale(self):
        pc = 0x1000
        words = [0x2c620003, 0x10400020, 0x00031080, 0x3c040000,
                 0x00822021, 0x8c852000, 0x00a00008, 0]
        memory = {0x2000: 0x1100, 0x2004: 0x1120, 0x2008: 0x1140}
        executable = lambda addr: 0x1000 <= addr < 0x2000 and addr % 4 == 0
        site = match_indexed_offset(words, pc, memory.get, executable)
        self.assertEqual(site, {'guard': pc, 'dispatch': pc + 24,
                                'default': 0x1088, 'table': 0x2000,
                                'targets': list(memory.values())})
        for i, bad in [(0, 0x2c640003), (1, 0x14400020), (2, 0x000310c0),
                       (4, 0x00822025), (5, 0x8c852004),
                       (6, 0x00800008), (7, 0x24420001)]:
            with self.subTest(index=i):
                changed = words.copy()
                changed[i] = bad
                self.assertIsNone(match_indexed_offset(
                    changed, pc, memory.get, executable))
        for bad in (None, 0x1121, 0x3000):
            changed = dict(memory)
            changed[0x2004] = bad
            self.assertIsNone(match_indexed_offset(
                words, pc, changed.get, executable))


if __name__ == '__main__':
    unittest.main()

