"""Fail-closed parsing of existing shadow horizon and overlap counters."""
from pathlib import Path
import sys
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_boundary_attribution import horizon_evidence, overlap_evidence


class BoundaryAttributionTest(unittest.TestCase):
    def test_horizon(self):
        raw = (b"EE horizon: shadow_only=1 normal_before=2 normal_before_without_iop=4 "
               b"normal_before_iop_lookahead=3 lookahead_mmio_free=2 lookahead_mmio_touched=1 "
               b"mmio_free_direct_touched=1 mmio_free_direct_quiet=1 alu_bound_candidates=1 "
               b"alu_bound_matched=1 alu_bound_mismatch=0 alu_owner_known=0 alu_owner_matched=0 "
               b"alu_certified=0 alu_certified_matched=0 unknown=0 dmac_sif0_only=4 "
               b"dmac_passive_sif0=3 gs_worker_barriers=2 iop_rpc_barriers=1 clock_barriers=0\n"
               b"EE horizon: source=barrier samples=5 before=0 reached=5\n"
               b"EE horizon: source=iop samples=5 before=2 reached=3\n")
        for name in (b"timer", b"scanout", b"cop0", b"none"):
            raw += b"EE horizon: source=" + name + b" samples=0 before=0 reached=0\n"
        result = horizon_evidence(raw)
        self.assertEqual(result["samples"], 10)
        self.assertEqual(result["quiet_lookahead_sample_percent"], 10)
        self.assertEqual(result["source_sample_percent"]["barrier"], 50)
        for invalid in (raw + raw, raw.replace(b"samples=5 before=0", b"samples=6 before=0"),
                        raw.replace(b"lookahead_mmio_free=2", b"lookahead_mmio_free=1")):
            with self.assertRaises(ValueError):
                horizon_evidence(invalid)

    def test_overlap(self):
        worker = dict(native_overlap_profile=True, pending=False,
                      ee_native_overlap_wall_ns=30, ee_native_overlap_intervals=2,
                      ee_native_pending_boundaries=5, ee_native_completed_at_entry=1,
                      ee_native_completed_at_exit=1, worker_execution_ns=100,
                      worker_queue_ns=2, controller_wait_ns=0, controller_wait_calls=0,
                      submitted_jobs=1, collected_jobs=1)
        self.assertEqual(overlap_evidence(worker)["overlap_to_collected_worker_wall_percent"], 30)
        for changes in (dict(native_overlap_profile=False), dict(ee_native_overlap_wall_ns=0),
                        dict(ee_native_completed_at_entry=5)):
            with self.assertRaises(ValueError):
                overlap_evidence(dict(worker, **changes))


if __name__ == "__main__":
    unittest.main()
