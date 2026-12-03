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
        focused = dict(replay.IDLE_CONFIRMATION_ARMS)
        self.assertEqual(focused["control"], focused["control-repeat"])
        self.assertEqual(focused["idle"], focused["idle-repeat"])
        self.assertEqual(focused["idle"], arms["idle"])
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

    def test_activation_evidence(self):
        policy = dict(replay.ARMS)["control"]
        receipt = {"executable_words": 30, "writes": 61}
        report = {"gs_fields_started": 5,
                  "vu1_worker": {"enabled": True, "collected_jobs": 3, "host_failures": 0, "rejected_jobs": 0},
                  "vu1_aot": {"native_pairs": 12, "interpreter_fallbacks": 0},
                  "m2_vif1_producer": {"vu_start_rejections": 0},
                  "timing_observer_failed": False, "m2_iop_guest_fault": False}
        lines = ["EE patch VSync optimization policy: idle_skip=0 horizon=0",
                 "EE successor links: 0", "EE event budget offset reuse: 0",
                 "EE patch VSync summary: active=1 fields=5 words=30",
                 "EE data patch VSync summary: fields=5 writes=61",
                 "VU1 deterministic observation join: 1", "VIF1 deterministic batch: 1",
                 "VIF1 batch VU1 limit: 32",
                 "EE direct dispatch: enabled (one architectural boundary per entry)",
                 "GS async: enabled (bounded ordered worker, fenced presentation/readback)",
                 "EE patch VSync: activated at dispatch=42 cycle=200",
                 "EE data patch VSync: activated at dispatch=42 cycle=200"]
        self.assertEqual(replay.patch_evidence("\n".join(lines), report, receipt, policy)["fields"], 5)
        for index in range(len(lines)):
            with self.subTest(index=index), self.assertRaises(ValueError):
                replay.patch_evidence("\n".join(lines[:index] + lines[index + 1:]), report, receipt, policy)
        bad = lines[:-1] + ["EE data patch VSync: activated at dispatch=43 cycle=200"]
        with self.assertRaises(ValueError):
            replay.patch_evidence("\n".join(bad), report, receipt, policy)

    def test_exact_comparison(self):
        a = {"report": {"pc": 4}, "trace": {"sha256": "a"}, "image": "b", "patch": {"fields": 1}}
        self.assertTrue(replay.compare(a, a)["equivalent"])
        for field, value in (("report", {"pc": 8}), ("trace", {"sha256": "c"}),
                             ("image", "c"), ("patch", {"fields": 2})):
            self.assertFalse(replay.compare(a, dict(a, **{field: value}))["equivalent"])


if __name__ == "__main__":
    unittest.main()
