"""Independent guest profile arm selection and paired comparison gates."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
import replay_ps2_patch_guest_pgo as guest


class PatchedGuestTests(unittest.TestCase):
    def test_isolated_training(self):
        control = {"original": "a", "projected": "b"}
        generate = {"original": "A", "projected": "B"}
        self.assertEqual(guest.choose_libraries(control, generate, "original"), ("A", "b"))
        self.assertEqual(guest.choose_libraries(control, generate, "projected"), ("a", "B"))
        with self.assertRaises(ValueError):
            guest.choose_libraries(control, generate, "both")
        with self.assertRaises(ValueError):
            guest.choose_libraries(control, {"original": "A"}, "original")

    def test_native_prior_refuses_unknown_archive(self):
        with tempfile.TemporaryDirectory() as temp:
            archive = Path(temp) / "unknown.zip"
            archive.write_bytes(b"unknown")
            with self.assertRaises(ValueError):
                guest.read_native_prior(archive, {}, {}, {})

    def test_matched_comparison(self):
        rows = [{"arm": arm, "wall_seconds": 40 if arm == "control" else 32,
                 "late_fields_per_second": 25 if arm == "control" else 30,
                 "comparison": {"equivalent": True}} for arm in guest.ORDER]
        result = guest.summarize(rows)
        self.assertAlmostEqual(result["wall_seconds"]["gain"], 0.25)
        self.assertAlmostEqual(result["late_fields_per_second"]["gain"], 0.2)
        self.assertTrue(result["wall_seconds"]["above_repeat_variation"])
        with self.assertRaises(ValueError):
            guest.summarize(rows[:3])
        rows[1]["comparison"]["equivalent"] = False
        with self.assertRaises(ValueError):
            guest.summarize(rows)


if __name__ == "__main__":
    unittest.main()
