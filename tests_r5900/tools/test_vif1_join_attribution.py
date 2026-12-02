"""P32 host-only join reason accounting regression."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from replay_vif1_join_attribution import COUNTERS, verify_profile, verify_dependency


class JoinProfileTest(unittest.TestCase):
    def test_overlapping_reasons(self):
        profile = dict.fromkeys(COUNTERS, 0)
        profile.update(idle_calls=4, pending_calls=3, requested_waits=1,
                       effective_waits=2, ready_at_entry=1, completed=2,
                       still_pending=1, controller_wait_ns=30, combinations=[
                           {"source": 1, "mask": 12, "calls": 1, "controller_wait_ns": 20},
                           {"source": 2, "mask": 63, "calls": 1, "controller_wait_ns": 10},
                           {"source": 1, "mask": 0, "calls": 1, "controller_wait_ns": 0}])
        result = verify_profile(profile, {"controller_wait_ns": 31})
        self.assertEqual(result["reason_counts_overlapping"]["dmac18"], 2)
        self.assertEqual(result["reason_counts_overlapping"]["intc0"], 2)
        self.assertEqual(result["reason_counts_overlapping"]["requested"], 1)
        self.assertEqual(sum(result["source_counts_exclusive"].values()), 3)
        self.assertEqual(result["not_ready_at_entry"], 2)
        self.assertEqual(result["unattributed_controller_wait_ns"], 1)
        self.assertEqual(result["controller_wait_ns_by_source"]["background"], 20)
        for bad in (dict(profile, pending_calls=4),
                    dict(profile, requested_waits=2),
                    dict(profile, effective_waits=3),
                    dict(profile, ready_at_entry=4),
                    dict(profile, completed=3),
                    dict(profile, combinations=profile["combinations"] + profile["combinations"][:1])):
            with self.assertRaises(ValueError):
                verify_profile(bad, {"controller_wait_ns": 31})
        with self.assertRaises(ValueError):
            verify_profile(profile, {"controller_wait_ns": 29})

    def test_dependency_partition(self):
        join = {"pending_calls": 2, "completed": 2, "controller_wait_ns": 100}
        worker = {"collected_jobs": 500, "controller_wait_calls": 500}
        first = {"mask": 57, "calls": 1, "completed": 1, "collected_jobs": 400,
                 "wait_calls": 400, "wait_ns": 80, "max_jobs": 400}
        second = {"mask": 55, "calls": 1, "completed": 1, "collected_jobs": 100,
                  "wait_calls": 100, "wait_ns": 20, "max_jobs": 100}
        result = verify_dependency({"buckets": [first, second]}, join, worker)
        self.assertEqual(result["max_jobs_per_service"], 400)
        self.assertEqual(result["collected_jobs"], 500)
        for bad in (dict(second, mask=57), dict(second, max_jobs=101),
                    dict(second, collected_jobs=99), dict(second, wait_calls=99),
                    dict(second, wait_ns=19), dict(second, completed=0)):
            with self.assertRaises(ValueError):
                verify_dependency({"buckets": [first, bad]}, join, worker)


if __name__ == "__main__":
    unittest.main()
