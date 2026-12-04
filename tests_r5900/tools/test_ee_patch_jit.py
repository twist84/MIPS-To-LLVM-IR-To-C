"""Conservative patch owner selection regressions."""
import copy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from prepare_ee_patch_jit import replacement_owners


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


if __name__ == "__main__":
    unittest.main()
