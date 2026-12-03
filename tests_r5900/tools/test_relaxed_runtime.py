#!/usr/bin/env python3
"""Check experimental axes without proprietary inputs or a host GPU."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from replay_relaxed_runtime import compare, matrix


class RelaxedMatrixTest(unittest.TestCase):
    def test_order_and_isolation(self):
        rows = list(matrix())
        self.assertEqual(len(rows), 20)
        for group in ("scheduler", "presentation", "locked"):
            arms = [[(name, window, speed, flags) for g, r, name, window, speed, flags in rows
                     if g == group and r == repeat] for repeat in (1, 2)]
            self.assertEqual(arms[0], list(reversed(arms[1])))
            self.assertEqual(arms[0][0][3], {})
        for group, _, name, window, speed, flags in rows:
            if group == "scheduler":
                self.assertFalse(window)
                self.assertEqual(speed, 0)
                self.assertNotIn("PS2_GS_PRESENT_INTERVAL", flags)
            if name == "backoff32":
                self.assertEqual(flags["PS2_VU1_BACKGROUND_POLL_BACKOFF"], "32")
                self.assertNotIn("PS2_VU1_BACKGROUND_POLL_STRIDE", flags)
                self.assertEqual(flags["PS2_VIF1_DETERMINISTIC_BATCH"], "0")
            if name == "adaptive":
                self.assertTrue(window)
                self.assertEqual(speed, 100)

    def test_differences_are_evidence(self):
        control = {"trace": {"samples": 1}, "raw_sha256": "a",
                   "fields": 60, "instruction_attempts": 100, "activation": "x"}
        row = dict(control, raw_sha256="b", fields=59, instruction_attempts=98)
        result = compare(row, {"pc": 2}, control, {"pc": 1})
        self.assertFalse(result["guest_report_match"])
        self.assertFalse(result["raw_image_match"])
        self.assertTrue(result["trace_match"])
        self.assertEqual(result["fields_delta"], -1)


if __name__ == "__main__":
    unittest.main()
