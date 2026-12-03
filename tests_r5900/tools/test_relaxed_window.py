#!/usr/bin/env python3
"""P2 matched-window suite structure and independent host audio evidence."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from replay_relaxed_window import audio_evidence, compare_frames, matrix


class RelaxedWindowTests(unittest.TestCase):
    def test_matrix(self):
        rows = list(matrix())
        self.assertEqual(len(rows), 14)
        for suite in ("unlimited", "locked-audio", "field-captures"):
            first = [row[2:] for row in rows if row[:2] == (suite, 1)]
            second = [row[2:] for row in rows if row[:2] == (suite, 2)]
            self.assertEqual(first, list(reversed(second)))
            for name, window, speed, dump, audio, flags in first:
                self.assertTrue(window)
                self.assertEqual(audio, suite == "locked-audio")
                self.assertEqual(speed, 100 if audio else 0)
                self.assertEqual(bool(dump), suite == "field-captures")
                if name != "deterministic":
                    self.assertEqual(flags["PS2_VIF1_DETERMINISTIC_BATCH"], "0")
                    self.assertNotIn("PS2_VU1_JOIN_AT_FIELD", flags)

    def test_audio(self):
        log = ("IOP host audio: status=active produced=8 queued=8 consumed=6 dropped=0 "
               "underrun=2 discarded=0 callbacks=1 depth=2 max_depth=8 shutdown_depth=2 "
               "prebuffer_silence=0 rebuffer_events=1 device_rate=48000 device_channels=2\n")
        self.assertEqual(audio_evidence(log)["underrun"], 2)
        with self.assertRaises(ValueError):
            audio_evidence(log + log)

    def test_fields(self):
        a = {1: "a", 121: "b", 241: "c"}
        b = {1: "a", 121: "different", 242: "c"}
        self.assertEqual(compare_frames(a, b), {
            "common": 2, "exact": 1, "different_fields": [121],
            "control_only": [241], "candidate_only": [242]})


if __name__ == "__main__":
    unittest.main()
