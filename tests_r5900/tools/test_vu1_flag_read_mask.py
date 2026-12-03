import random
import unittest

from vu1_flag_read_mask import select_slot, transform


class FlagReadMaskTests(unittest.TestCase):
    def test_every_mask_and_rotation(self):
        for head in range(8):
            for mask in range(256):
                expected = next((head - k) & 7 for k in range(1, 9)
                                if k == 8 or mask & (1 << ((head - k) & 7)))
                self.assertEqual(select_slot(head, mask), expected)

    def test_wraparound_timestamps_and_head(self):
        rng = random.Random(16)
        for i in range(10000):
            head, now = rng.getrandbits(32), rng.getrandbits(32)
            times = [rng.getrandbits(32) if i & 1 else
                     (now + rng.randint(-12, 12)) & 0xffffffff for _ in range(8)]
            visible = [((t + 4) & 0xffffffff) <= now for t in times]
            mask = sum(int(v) << j for j, v in enumerate(visible))
            expected = next((head - k) & 7 for k in range(1, 9)
                            if k == 8 or visible[(head - k) & 7])
            self.assertEqual(select_slot(head, mask), expected)

    def test_changed_helper_refused(self):
        with self.assertRaises(ValueError):
            transform("define internal i32 @vu_flag_read() { ret i32 0 }")


if __name__ == "__main__":
    unittest.main()
