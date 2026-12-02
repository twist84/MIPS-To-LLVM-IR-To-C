"""Byte-span classification must not assume unowned executable bytes are data."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools_r5900'))
from audit_ps2_patch_spans import classify, data_plan_bytes
from test_elf_patch_projection import fixture
from common.ps2_patches import PatchWrite


class SpanTests(unittest.TestCase):
    def test_mixed_spans(self):
        data = fixture([(1, 0x180, 0x200000, 0x200000, 16, 32, 6, 4)])
        metadata = {'functions': [{'ir_path': 'code.ll', 'owned_instruction_pcs': ['0x100004', '0x100008'], 'insn_count': 2}]}
        writes = [PatchWrite(1, 0x100006, 0x12345678, 1),
                  PatchWrite(1, 0x100010, 1, 2), PatchWrite(1, 0x100021, 1, 3, 1),
                  PatchWrite(1, 0x300002, 1, 4, 2), PatchWrite(1, 0x200001, 1, 5, 1),
                  PatchWrite(1, 0x10001f, 1, 6, 2)]
        rows = classify(data, writes, metadata)
        self.assertEqual([r['classification'] for r in rows], [
            'owned_executable', 'unowned_executable_review', 'bss_candidate',
            'unmapped_ram_candidate', 'nonexec_file_candidate', 'mixed_or_ambiguous'])
        self.assertEqual([r['runtime_data_candidate'] for r in rows], [False, False, True, True, True, False])
        self.assertEqual(rows[0]['instruction_owners'], {'0x00100004': ['code.ll'], '0x00100008': ['code.ll']})
        for bad in (PatchWrite(1, 0x01ffffff, 0, 1), PatchWrite(1, 0x100004, 256, 1, 1)):
            with self.assertRaises(ValueError):
                classify(data, [bad], metadata)
        self.assertEqual(classify(data, [writes[3]], {'functions': [
            {'ir_path': 'dynamic.ll', 'owned_instruction_pcs': ['0x300000'], 'insn_count': 1}]})[0]['classification'],
            'owned_outside_elf_review')

    def test_data_plan(self):
        data = fixture([])
        metadata = {'functions': []}
        writes = [PatchWrite(1, 0x100021, 0x12, 1, 1),
                  PatchWrite(1, 0x300003, 0x3456, 2, 2),
                  PatchWrite(1, 0x300008, 0x12345678, 3, 4)]
        rows = classify(data, writes, metadata)
        self.assertEqual(data_plan_bytes(rows),
                         b'ps2-data-vsync-v1\n3\n00100021 1 00000012\n00300003 2 00003456\n00300008 4 12345678\n')
        for invalid in ([], [rows[0], rows[0]], [dict(rows[0], timing=0)],
                        [dict(rows[0], classification='nonexec_file_candidate')],
                        [dict(rows[0], classification='unowned_executable_review')],
                        [dict(rows[0], instruction_owners={'0x100020': ['code.ll']})]):
            with self.assertRaises(ValueError):
                data_plan_bytes(invalid)

    def test_protected_and_ambiguous(self):
        for data, address, expected in (
                (fixture([(1, 0x100, 0x200000, 0x200000, 8, 8, 6, 4)]), 0x200000, 'protected_or_aliased_file_review'),
                (fixture([(1, 0x180, 0x100004, 0x100004, 8, 8, 6, 4)]), 0x100004, 'mixed_or_ambiguous')):
            self.assertEqual(classify(data, [PatchWrite(1, address, 1, 1)], {'functions': []})[0]['classification'], expected)


if __name__ == '__main__':
    unittest.main()
