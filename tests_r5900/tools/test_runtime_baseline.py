#!/usr/bin/env python3
"""Offline baseline evidence tests; no game binaries required."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from audit_runtime_baseline import inspect_archive


def row(kind, dispatches, ms, fields):
    pc = " pc=0x00100000" if kind == "progress" else ""
    return (f"EE {kind}: dispatched={dispatches}{pc} elapsed_ms={ms} "
            "native_ms=1.0 report_ms=0.1 slowest_native_pc=0x00100000 "
            f"slowest_native_ms=0.1 iop_ms=1.0 compile_wait_ms=0.0 fields={fields}\n")


class BaselineTest(unittest.TestCase):
    def fixture(self, folder, log=None, report_fields=60, duplicate=False):
        path = Path(folder) / "runtime.zip"
        report = {"schema": "ee-game-run-report-v1", "snapshot_kind": "stopped",
                  "dispatches": 400, "gs_fields_started": report_fields,
                  "guest_instruction_attempts": 1000,
                  "m2_gs_presentation": {"guest_fields_started": report_fields,
                      "window_present_attempts": 60, "valid_scanout_attempts": 58,
                      "window_present_succeeded": 50, "skipped_window_fields": 0,
                      "gpu_committed_draws": 1200, "captures": {"gpu_display": {
                          "file_written": True, "width": 1, "height": 1}}}}
        provenance = {"schema": "ee-retail-replay-provenance-v1", "git_head": "fixture",
                      "tracked_tree_dirty": False, "pad0_replay_configured": False,
                      "environment": {}}
        if log is None:
            log = (row("progress", 100, 200, 10) + row("progress", 200, 500, 30)
                   + row("progress", 300, 750, 45) + row("timing", 400, 1000, 60)
                   + "[gpu] display aspect=16:9\n")
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("first-boot.json", json.dumps(report))
            archive.writestr("replay-provenance.json", json.dumps(provenance))
            archive.writestr("boot.log", log)
            archive.writestr("gs-webgpu.ppm", b"P6\n1 1\n255\n\x00\x01\x02")
        return path

    def test_rates(self):
        with tempfile.TemporaryDirectory() as folder:
            path = self.fixture(folder)
            result = inspect_archive(path, 200, 300)
            self.assertEqual(result["whole_run"]["guest_fields_per_second"], 60)
            self.assertEqual(result["late_window"]["guest_fields_per_second"], 60)
            self.assertEqual(result["presentation"]["successful_calls_per_second"], 50)
            self.assertEqual(result["raw_ppm"]["width"], 1)
            self.assertIsNone(result["display_ppm"])
            self.assertEqual(result["aspect_transitions"], ["16:9"])
            self.assertIsNone(inspect_archive(path)["late_window"])

    def test_reject_mismatch(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaisesRegex(ValueError, "timing/report mismatch"):
                inspect_archive(self.fixture(folder, report_fields=61))

    def test_reject_mixed_runs(self):
        with tempfile.TemporaryDirectory() as folder:
            log = row("timing", 400, 1000, 60) * 2
            with self.assertRaisesRegex(ValueError, "exactly one terminal"):
                inspect_archive(self.fixture(folder, log=log))

    def test_reject_nonmonotonic(self):
        with tempfile.TemporaryDirectory() as folder:
            log = (row("progress", 200, 500, 30) + row("progress", 100, 200, 10)
                   + row("timing", 400, 1000, 60))
            with self.assertRaisesRegex(ValueError, "nonmonotonic"):
                inspect_archive(self.fixture(folder, log=log))


if __name__ == "__main__":
    unittest.main()
