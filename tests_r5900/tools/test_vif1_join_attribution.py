"""P32 host-only join reason accounting regression."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from replay_vif1_join_attribution import COUNTERS, verify_profile, verify_dependency, reconcile_batched_worker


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

    def test_batch_transport_exact_guest_count(self):
        baseline = {"submitted_jobs": 100, "collected_jobs": 100,
                    "controller_wait_calls": 100, "attempted_pairs": 12345,
                    "pending": False, "rejected_jobs": 0, "discarded_jobs": 0,
                    "host_failures": 0, "controller_poll_calls": 0, "controller_empty_polls": 0}
        worker = dict(baseline, submitted_jobs=40, collected_jobs=40, controller_wait_calls=40)
        row = {"batched_jobs": 20, "extra_launches": 60, "vif1_starts": 100}
        actual = {"vu1_worker": dict(worker)}
        expected = {"vu1_worker": baseline}
        result = reconcile_batched_worker(actual, expected, row, 8)
        self.assertEqual(result["saved_handoffs"], 60)
        self.assertEqual(actual, expected)
        for bad in (dict(row, extra_launches=59), dict(row, vif1_starts=99),
                    dict(row, batched_jobs=0), dict(row, batched_jobs=41)):
            with self.assertRaises(ValueError):
                reconcile_batched_worker({"vu1_worker": dict(worker)}, expected, bad, 8)
        for bad in (dict(worker, collected_jobs=39), dict(worker, controller_wait_calls=39),
                    dict(worker, rejected_jobs=1), dict(worker, pending=True)):
            with self.assertRaises(ValueError):
                reconcile_batched_worker({"vu1_worker": bad}, expected, row, 8)
        changed_pairs = {"vu1_worker": dict(worker, attempted_pairs=12344)}
        reconcile_batched_worker(changed_pairs, expected, row, 8)
        self.assertNotEqual(changed_pairs, expected)

    def test_batch_comparison_order_and_noise_gate(self):
        from replay_vif1_join_attribution import batch_comparison_order, summarize_batch_comparison
        order = batch_comparison_order()
        self.assertEqual(len(order), 12)
        rows = []
        for group, arm, limit in order:
            self.assertEqual(limit, {"a": 0, "a2": 0, "b8": 8, "b32": 32}[arm])
            hz = {"a": 20, "a2": 20.2, "b8": 20.21, "b32": 22}[arm]
            rows.append({"comparison_group": group, "comparison_arm": arm,
                         "wall_seconds": 1000 / hz,
                         "window": {"guest_fields_per_second": hz},
                         "final_dispatch_window": {"guest_fields_per_second": hz}})
        result = summarize_batch_comparison(rows)
        self.assertFalse(result["all_groups_above_noise"]["b8"])
        self.assertTrue(result["all_groups_above_noise"]["b32"])
        with self.assertRaises(ValueError):
            summarize_batch_comparison(rows[:-1])

    def test_matched_pgo_comparison_order_and_gates(self):
        from replay_vif1_join_attribution import pgo_comparison_order, summarize_pgo_comparison
        order = pgo_comparison_order()
        self.assertEqual(len(order), 15)
        rows = []
        for group, arm, limit in order:
            self.assertEqual(limit, 32 if arm in ("a", "a2", "b") else 0)
            hz = {"a": 20, "a2": 20.2, "c": 24, "c2": 24.2, "b": 26}[arm]
            rows.append({"comparison_group": group, "comparison_arm": arm,
                         "wall_seconds": 1000 / hz,
                         "window": {"guest_fields_per_second": hz},
                         "final_dispatch_window": {"guest_fields_per_second": hz}})
        result = summarize_pgo_comparison(rows)
        self.assertTrue(result["all_groups_above_noise"]["host_pgo"])
        self.assertTrue(result["all_groups_above_noise"]["batch32"])
        changed = [dict(row) for row in rows]
        candidate = next(row for row in changed if row["comparison_arm"] == "b")
        candidate["window"] = {"guest_fields_per_second": 24.21}
        result = summarize_pgo_comparison(changed)
        self.assertTrue(result["all_groups_above_noise"]["host_pgo"])
        self.assertFalse(result["all_groups_above_noise"]["batch32"])
        with self.assertRaises(ValueError):
            summarize_pgo_comparison(rows[:-1])
        with self.assertRaises(ValueError):
            summarize_pgo_comparison(rows[:-1] + [rows[-2]])

    def test_repeat_pgo_batch_order_and_noise_gate(self):
        from replay_vif1_join_attribution import repeat_pgo_batch_order, summarize_repeat_pgo_batch
        order = repeat_pgo_batch_order()
        self.assertEqual(len(order), 9)
        for position in range(3):
            self.assertEqual({order[group * 3 + position][1] for group in range(3)}, {"a", "a2", "b"})
        rows = []
        for group, arm, limit in order:
            self.assertEqual(limit, 32 if arm == "b" else 0)
            hz = {"a": 25, "a2": 25.2, "b": 27}[arm]
            rows.append({"comparison_group": group, "comparison_arm": arm,
                         "wall_seconds": 1000 / hz,
                         "window": {"guest_fields_per_second": hz},
                         "final_dispatch_window": {"guest_fields_per_second": hz}})
        result = summarize_repeat_pgo_batch(rows)
        self.assertTrue(result["all_groups_above_noise"])
        changed = [dict(row) for row in rows]
        next(row for row in changed if row["comparison_arm"] == "b")["window"] = {
            "guest_fields_per_second": 25.21}
        self.assertFalse(summarize_repeat_pgo_batch(changed)["all_groups_above_noise"])
        with self.assertRaises(ValueError):
            summarize_repeat_pgo_batch(rows[:-1])
        with self.assertRaises(ValueError):
            summarize_repeat_pgo_batch(rows[:-1] + [rows[-2]])


if __name__ == "__main__":
    unittest.main()
