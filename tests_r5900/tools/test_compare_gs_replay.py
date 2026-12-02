import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from compare_gs_replay import parse_overrides, replay_records, require_match


class ReplayComparisonTests(unittest.TestCase):
    def test_match_and_divergence(self):
        lines = ("GS replay record=1 display=1x1 field=9 hash=0123456789abcdef\n"
                 "GS replay record=2 end vram=0123456789abcdef draws=4\n")
        baseline = replay_records("adapter log\n" + lines)
        require_match(baseline, replay_records(lines))
        with self.assertRaises(ValueError):
            require_match(baseline, replay_records(lines.replace("draws=4", "draws=5")))
        with self.assertRaises(ValueError):
            require_match(baseline, baseline[1:])

    def test_invalid_records(self):
        for text in ("", "GS replay record=2 read vram=0123456789abcdef draws=4",
                     "GS replay record=1 end vram=bad draws=4",
                     "GS replay record=2 end vram=0123456789abcdef draws=4\n"
                     "GS replay record=1 end vram=0123456789abcdef draws=4"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                replay_records(text)

    def test_overrides(self):
        self.assertEqual(parse_overrides(["PS2_RASTER_TILE=8"]), {"PS2_RASTER_TILE": "8"})
        for values in (["PS2_GS_CAPTURE=file"], ["BAD=1"], ["PS2_A=1", "PS2_A=2"]):
            with self.assertRaises(ValueError):
                parse_overrides(values)


if __name__ == "__main__":
    unittest.main()
