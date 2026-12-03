"""Guarded optimized interactive launch tests; no retail assets required."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
import launch_ps2_optimized_patch as pilot


class OptimizedPilotTests(unittest.TestCase):
    def test_exact_checkout_pin_alias(self):
        self.assertEqual(pilot.ACCEPTED_PIN, "873ccfaeb3a96440d48313cf1280835475084760")
        self.assertEqual(pilot.ACCEPTED_CHECKOUT_PINS, frozenset((
            "873ccfaeb3a96440d48313cf1280835475084760",
            "dd3c350fbfc01dcd765d938a61973be9295d8b33",
        )))
        self.assertNotIn("0" * 40, pilot.ACCEPTED_CHECKOUT_PINS)

    def test_unaccepted_archive(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "evidence.zip"
            path.write_bytes(b"unaccepted")
            with self.assertRaises(ValueError):
                pilot.accepted_receipt(path)

    def test_retained_artifacts(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            runner = root / "runner-native" / "ee_game_runner.exe"
            runner.parent.mkdir()
            runner.write_bytes(b"runner")
            dll = runner.parent / "wgpu_native.dll"
            dll.write_bytes(b"dependency")
            libs = {}
            expected = []
            for arm in pilot.ARMS:
                path = root / ("guest-pgo-" + arm) / "use" / "game-translated.dll"
                path.parent.mkdir(parents=True)
                path.write_bytes(arm.encode())
                libs[arm] = pilot.replay.digest(path)
                expected.append(path)
            receipt = {"authentication": {"runner_sha256": pilot.replay.digest(runner)},
                       "runner_dependencies": {dll.name: pilot.replay.digest(dll)},
                       "library_sha256": {"pgo": libs}}
            self.assertEqual(pilot.retained_paths(root, root, receipt), (runner, tuple(expected)))
            dll.write_bytes(b"tampered")
            with self.assertRaises(ValueError):
                pilot.retained_paths(root, root, receipt)
            dll.write_bytes(b"dependency")
            expected[1].write_bytes(b"tampered")
            with self.assertRaises(ValueError):
                pilot.retained_paths(root, root, receipt)

    def test_interactive_command(self):
        command = pilot.interactive_command(Path("runner.exe"), Path("pair"), Path("data.txt"),
                                            Path("disc"), (Path("a.dll"), Path("b.dll")), 400)
        self.assertEqual(command[2], "a.dll")
        self.assertIn("--patch-vsync-library=b.dll", command)
        self.assertIn("--gs-webgpu-window", command)
        self.assertIn("--memcard-discard-writes", command)
        self.assertIn("--ee-clock=reference-compat", command)
        self.assertNotIn("--trace", command)
        self.assertIn("--max-dispatches=400", command)

    def test_live_environment(self):
        card = Path("card.ps2")
        env = pilot.replay.replay_environment(card, "100:1:cross", 1795671645)
        receipt = {"environment": pilot.host.comparable_environment(env)}
        live = pilot.interactive_environment(card, receipt)
        self.assertNotIn("PS2_PAD0_SCRIPT", live)
        self.assertEqual(live["PS2_IDLE_SKIP"], "1")
        self.assertEqual(live["PS2_VU1_REQUIRE_NATIVE"], "1")
        self.assertEqual(live["PS2_HOST_AUDIO"], "0")
        receipt["environment"]["PS2_VU1_REQUIRE_NATIVE"] = "0"
        with self.assertRaises(ValueError):
            pilot.interactive_environment(card, receipt)


if __name__ == "__main__":
    unittest.main()
