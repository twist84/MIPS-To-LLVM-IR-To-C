"""Distinguish gameplay entry ownership from cold-discovered blocks."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from audit_ps2_patch_gameplay import coverage_delta


class GameplayCoverageTests(unittest.TestCase):
    def test_missing_entries_and_blocks(self):
        prod = {"functions": [
            {"vaddr": "0x1000", "block_pcs": ["0x1000", "0x1004"]},
            {"vaddr": "0x2000", "block_pcs": ["0x2000", "0x2004"]},
            {"vaddr": "0x3000", "block_pcs": ["0x3000"]}]}
        candidate = {"functions": [
            {"vaddr": "0x1000", "block_pcs": ["0x1000", "0x1004", "0x2000"]}]}
        self.assertEqual(coverage_delta(prod, candidate), {
            "missing_module_entries": ["0x00002000", "0x00003000"],
            "missing_dispatch_entries": ["0x00003000"],
            "missing_production_block_pcs": ["0x00002004", "0x00003000"]})
        self.assertTrue(all(not values for values in coverage_delta(prod, prod).values()))


if __name__ == "__main__":
    unittest.main()
