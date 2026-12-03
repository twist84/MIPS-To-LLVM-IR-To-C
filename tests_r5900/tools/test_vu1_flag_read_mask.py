import hashlib
import platform
import random
import sys
import unittest

from vu1_flag_read_mask import READ, READ_SHA, select_slot, transform

ORIGINAL = """define internal i32 @vu_flag_read(ptr %head, ptr %times, ptr %values,
    i32 %now) alwaysinline {
entry:
  %h = load i32, ptr %head, align 4
  br label %scan
scan:
  %k = phi i32 [1, %entry], [%next, %scan]
  %offset = sub i32 %h, %k
  %index = and i32 %offset, 7
  %tp = getelementptr i32, ptr %times, i32 %index
  %ts = load i32, ptr %tp, align 4
  %ready = add i32 %ts, 4
  %visible = icmp ule i32 %ready, %now
  %oldest = icmp eq i32 %k, 8
  %done = or i1 %visible, %oldest
  %next = add i32 %k, 1
  br i1 %done, label %result, label %scan
result:
  %vp = getelementptr i32, ptr %values, i32 %index
  %value = load i32, ptr %vp, align 4
  ret i32 %value
}"""
DECLARATION = "declare i32 @llvm.ctlz.i32(i32, i1 immarg)"
SUPPORTED = sys.byteorder == "little" and platform.machine().lower() in ("x86_64", "amd64")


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

    @unittest.skipUnless(SUPPORTED, "requires little-endian x86-64")
    def test_real_helper_admitted_with_lf_and_crlf(self):
        self.assertEqual(hashlib.sha256(ORIGINAL.encode()).hexdigest(), READ_SHA)
        source = ORIGINAL + "\n" + DECLARATION + "\n"
        expected = READ + "\n" + DECLARATION + "\n"
        for ending in ("\n", "\r\n"):
            with self.subTest(ending=repr(ending)):
                actual, evidence = transform(source.replace("\n", ending))
                self.assertEqual(actual, expected)
                self.assertEqual(evidence["original_helper_sha256"], READ_SHA)
                self.assertEqual(evidence["replacement_helper_sha256"],
                                 hashlib.sha256(READ.encode()).hexdigest())

    @unittest.skipUnless(SUPPORTED, "requires little-endian x86-64")
    def test_real_changed_helper_refused(self):
        source = ORIGINAL.replace("add i32 %ts, 4", "add i32 %ts, 5") + "\n" + DECLARATION
        with self.assertRaisesRegex(ValueError, "helper semantics changed"):
            transform(source)

    def test_changed_helper_refused(self):
        with self.assertRaises(ValueError):
            transform("define internal i32 @vu_flag_read() { ret i32 0 }")


if __name__ == "__main__":
    unittest.main()
