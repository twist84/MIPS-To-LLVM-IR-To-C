"""Exercise duplicate PC/hash registration slots and fail-closed comparison."""
import copy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from packed_profile_compare import P6_TARGETS, P8_EXTRA_TARGETS, compare_packed_profiles


def profile():
    identities = sorted(P6_TARGETS | P8_EXTRA_TARGETS) + [(0, "duplicate")] * 3
    return {"checkpoints": [{"dispatch": 1, "fields": 1}, {"dispatch": 2, "fields": 2}],
            "program_deltas": [
                {"library_index": index, "pc": pc, "code_fnv1a64": digest,
                 "profiled_attempts": 2, "profiled_pairs": 10, "compiled_exclusive_ns": 100}
                for index, (pc, digest) in enumerate(identities)]}


class PackedProfileTest(unittest.TestCase):
    def test_duplicate_non_target_identity(self):
        a = profile()
        b = copy.deepcopy(a)
        b["program_deltas"].reverse()
        b["program_deltas"][0]["compiled_exclusive_ns"] = 80
        result = compare_packed_profiles(a, b)["programs"]
        self.assertEqual(len(result), 8)
        self.assertEqual([row["library_index"] for row in result], list(range(8)))
        self.assertAlmostEqual(result[-1]["ns_per_pair_change_percent"], -20)
        self.assertEqual(sum(row["additional_transform"] for row in result), 3)

    def test_reject_invalid_slots(self):
        a = profile()
        for mutation in (
                lambda b: b["program_deltas"].append(copy.deepcopy(b["program_deltas"][0])),
                lambda b: b["program_deltas"][0].update(code_fnv1a64="different"),
                lambda b: b["program_deltas"][0].update(profiled_pairs=-1),
                lambda b: b["program_deltas"].pop()):
            b = copy.deepcopy(a)
            mutation(b)
            with self.assertRaises(ValueError):
                compare_packed_profiles(a, b)

    def test_require_all_hot_targets(self):
        a = profile()
        a["program_deltas"][0]["profiled_pairs"] = 0
        with self.assertRaises(ValueError):
            compare_packed_profiles(a, copy.deepcopy(a))


if __name__ == "__main__":
    unittest.main()
