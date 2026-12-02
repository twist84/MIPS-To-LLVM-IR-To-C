import unittest
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from audit_ee_jump_tables import match, match_indexed_offset


class JumpTableTests(unittest.TestCase):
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
