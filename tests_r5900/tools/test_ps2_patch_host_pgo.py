"""Pure evidence and comparison gates for the patched host-only experiment."""
from pathlib import Path
import tempfile
import unittest

from test_elf_patch_projection import fixture  # repository import paths
import replay_ps2_patch_host_pgo as host


class HostReplayTests(unittest.TestCase):
    def test_receipt_and_trace(self):
        self.assertEqual(host.without_runner({"runner_sha256": "x", "pair": "p"}), {"pair": "p"})
        self.assertEqual(host.trace_bytes(b"dispatch=1\r\nnoise\n"), host.trace_bytes(b"dispatch=1\n"))
        with self.assertRaises(ValueError):
            host.trace_bytes(b"noise")
        self.assertEqual(host.comparable_environment({"PS2_MEMCARD": "a", "PS2_IDLE_SKIP": "1", "PATH": "p"}),
                         {"PS2_IDLE_SKIP": "1"})
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "bad.zip"
            path.write_bytes(b"not an authenticated archive")
            with self.assertRaises(ValueError):
                host.read_prior(path)

    def test_repeat_comparison(self):
        times = {"control": 100, "thinlto": 80, "pgo": 60}
        rows = [{"arm": arm, "wall_seconds": times[arm],
                 "late_fields_per_second": 1000 / times[arm],
                 "comparison": {"equivalent": True}} for arm in host.ORDER]
        result = host.summarize(rows)
        self.assertTrue(result["wall_seconds"]["gains"]["combined"]["above_repeat_variation"])
        self.assertAlmostEqual(result["late_fields_per_second"]["gains"]["pgo"]["gain"], 1 / 3)
        rows[0]["comparison"]["equivalent"] = False
        with self.assertRaises(ValueError):
            host.summarize(rows)
        with self.assertRaises(ValueError):
            host.summarize(rows[1:])

    def test_native_comparison(self):
        rows = [{"arm": arm, "wall_seconds": 40 if arm == "control" else 32,
                 "late_fields_per_second": 20 if arm == "control" else 25,
                 "comparison": {"equivalent": True}} for arm in host.NATIVE_ORDER]
        result = host.summarize_native(rows)
        self.assertAlmostEqual(result["wall_seconds"]["gain"], 0.25)
        self.assertAlmostEqual(result["late_fields_per_second"]["gain"], 0.25)
        self.assertTrue(result["wall_seconds"]["above_repeat_variation"])
        with self.assertRaises(ValueError):
            host.summarize_native(rows[1:])
        rows[1]["comparison"]["equivalent"] = False
        with self.assertRaises(ValueError):
            host.summarize_native(rows)
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "wrong.zip"
            path.write_bytes(b"wrong")
            with self.assertRaises(ValueError):
                host.read_host_prior(path, {}, {})

    def test_late_interval(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "stderr.log"
            path.write_bytes(b"EE progress: dispatched=35004416 pc=0x1 elapsed_ms=1000.0 fields=2396\n"
                             b"EE progress: dispatched=39993344 pc=0x1 elapsed_ms=5000.0 fields=2508\n")
            self.assertEqual(host.late_rate(path), 28.0)
            path.write_bytes(b"EE progress: dispatched=35004416 pc=0x1 elapsed_ms=1000.0 fields=2396\n")
            with self.assertRaises(ValueError):
                host.late_rate(path)


if __name__ == "__main__":
    unittest.main()
