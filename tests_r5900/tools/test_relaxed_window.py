#!/usr/bin/env python3
"""P2 matched-window suite structure and independent host audio evidence."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from replay_relaxed_window import (audio_evidence, compare_frames, matrix, p3_matrix, p4_matrix,
                                   iop_kernel_evidence, verify_p4_markers)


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

    def test_p3_matrix(self):
        rows = list(p3_matrix())
        self.assertEqual(len(rows), 12)
        first = [row[2:] for row in rows if row[:2] == ("throughput", 1)]
        second = [row[2:] for row in rows if row[:2] == ("throughput", 2)]
        self.assertEqual(first, list(reversed(second)))
        for name, window, speed, dump, audio, flags in first:
            self.assertTrue(window)
            self.assertEqual((speed, dump, audio), (0, 0, False))
            self.assertEqual(flags["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"], "0")
            self.assertNotIn("PS2_RUNTIME_PROFILE", flags)
            self.assertNotIn("PS2_GS_PRESENT_INTERVAL", flags)
        profile = [row for row in rows if row[0] == "attribution"]
        self.assertEqual([row[2] for row in profile], ["deterministic", "field-join"])
        self.assertTrue(all(row[-1]["PS2_RUNTIME_PROFILE"] == "1" for row in profile))

    def test_p4_matrix(self):
        rows = list(p4_matrix())
        self.assertEqual(len(rows), 15)
        first = [row[2:] for row in rows if row[:2] == ("throughput", 1)]
        second = [row[2:] for row in rows if row[:2] == ("throughput", 2)]
        self.assertEqual(first, list(reversed(second)))
        for name, window, speed, dump, audio, flags in first:
            self.assertEqual((window, speed, dump, audio), (True, 0, 0, False))
            self.assertEqual(flags["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"], "0")
            self.assertNotIn("PS2_GS_PRESENT_INTERVAL", flags)
            self.assertNotIn("PS2_RUNTIME_PROFILE", flags)
            self.assertNotIn("PS2_VU1_JOIN_AT_FIELD", flags)
        self.assertEqual(rows[-1][-1]["PS2_PROFILE_IOP_KERNEL"], "1")
        self.assertEqual(rows[-1][0], "attribution")

    def test_p4_markers_and_iop_kernel_evidence(self):
        stdout = "VU1 background poll stride: 2\nEE fastmem quad: enabled (128-bit physical RAM)\n"
        verify_p4_markers(stdout, "", {"PS2_VU1_BACKGROUND_POLL_STRIDE": "2",
                                       "PS2_EE_FASTMEM_QUAD": "1"})
        with self.assertRaises(ValueError):
            verify_p4_markers(stdout, "", {"PS2_VU1_BACKGROUND_POLL_STRIDE": "4"})
        with self.assertRaises(ValueError):
            verify_p4_markers(stdout, "", {"PS2_VU1_BACKGROUND_POLL_STRIDE": "2",
                                           "PS2_EE_FASTMEM_SCALAR": "1"})
        phases = ("wake_irq", "ready", "idle_deadline", "idle_advance",
                  "guest_context", "guest_cpu")
        log = "\n".join(f"IOP kernel profile: kind={kind} phase={phase} "
                        "sampled_batches=100 calls=90 ns=2500"
                        for kind in ("no_guest", "guest") for phase in phases)
        self.assertEqual(len(iop_kernel_evidence(log)), 12)
        with self.assertRaises(ValueError):
            iop_kernel_evidence(log + "\n" + log)
        with self.assertRaises(ValueError):
            iop_kernel_evidence(log.splitlines()[0])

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
