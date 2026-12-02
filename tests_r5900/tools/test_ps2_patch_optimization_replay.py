"""Synthetic pure tests for matched patched replay policy and evidence."""
from pathlib import Path
import tempfile
import unittest

from test_elf_patch_projection import fixture  # establishes repository import paths
import replay_ps2_patch_optimization as replay


class ReplayTests(unittest.TestCase):
    def test_policy_and_trace(self):
        base = replay.replay_environment(Path("card"), "1:1:cross", 123)
        self.assertEqual(base["PS2_VIF1_BATCH_VU1_LIMIT"], "32")
        self.assertEqual(base["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"], "1")
        arms = dict(replay.ARMS)
        self.assertEqual(arms["control"], arms["control-repeat"])
        self.assertEqual(replay.policy_env(base, arms["combined"])["PS2_IDLE_SKIP"], "1")
        self.assertNotIn("PS2_IDLE_SKIP", base)
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "log"
            path.write_bytes(b"noise\ndispatch=1\r\ndispatch=2\n")
            a = replay.trace_identity(path)
            path.write_bytes(b"dispatch=1\ndispatch=2\n")
            self.assertEqual(a, replay.trace_identity(path))
            path.write_bytes(b"noise only\n")
            with self.assertRaises(ValueError):
                replay.trace_identity(path)

    def test_exact_comparison(self):
        a = {"report": {"pc": 4}, "trace": {"sha256": "a"}, "image": "b", "patch": {"fields": 1}}
        self.assertTrue(replay.compare(a, a)["equivalent"])
        for field, value in (("report", {"pc": 8}), ("trace", {"sha256": "c"}),
                             ("image", "c"), ("patch", {"fields": 2})):
            self.assertFalse(replay.compare(a, dict(a, **{field: value}))["equivalent"])


if __name__ == "__main__":
    unittest.main()
