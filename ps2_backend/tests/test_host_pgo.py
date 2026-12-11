"""Focused offline qualification tests; no game, compiler or profile runtime required."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
import merge_host_pgo as pgo


def write_json(path, value):
    path.write_text(json.dumps(value), encoding="utf-8")


def fixture(folder, runner_hash):
    folder.mkdir()
    report = {
        "dispatches": 40000000, "guest_instruction_attempts": 12142594038,
        "gs_fields_started": 2509,
        "vu1_aot": {"native_runs": 382637, "native_pairs": 446587399,
                    "interpreter_fallbacks": 0},
        "vu1_worker": {"submitted_jobs": 55730, "worker_execution_ns": 10,
                       "worker_queue_ns": 20, "controller_wait_ns": 30},
        "m2_gs_presentation": {"window_present_succeeded": 2509},
    }
    write_json(folder / "runner-report.json", report)
    (folder / "runner.log").write_bytes(b"dispatch=1 pc=0x1234\n" * 169587)
    for name in ("gs-display.ppm", "gs-upload.ppm", "gs-webgpu.ppm", "gs-webgpu-display.ppm"):
        (folder / name).write_bytes(b"P6\n1 1\n255\n\0\0\0")
    receipt = {
        "schema": "ps2-native-replay-session-v1", "exit_code": 4,
        "timed_out": False, "expansion_budget_reached": False,
        "max_dispatches": 40000000, "miss_budget": 128, "expanded_functions": 91,
        "report": {"sha256": pgo.sha256(folder / "runner-report.json")},
        "log_sha256": pgo.sha256(folder / "runner.log"),
        "runner_environment": {"PS2_EE_ORC_OBJECT_CACHE": str(folder),
                               "PS2_RUNTIME_PROFILE": "0"},
        "runner_arguments": ["game.elf", "game.dll", "--report=" + str(folder)],
        "ordinary_discovery_admissions": list(range(91)),
        "ordinary_discovery_journal": {"entries": list(range(91))},
        "elf_sha256": "elf", "selection": {"library_sha256": "library"},
        "orc_bridge_sha256": "bridge", "runner_sha256": runner_hash,
    }
    write_json(folder / "session.json", receipt)


class HostPgoTest(unittest.TestCase):
    def test_merge_and_refusals(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sdk, build = root / "sdk", root / "build"
            (sdk / "bin").mkdir(parents=True)
            (build / "replay").mkdir(parents=True)
            runner = build / "replay" / "ee_game_runner.exe"
            clang = sdk / "bin" / "clang++.exe"
            profdata = sdk / "bin" / "llvm-profdata.exe"
            for path in (runner, clang, profdata):
                path.write_bytes(path.name.encode())
            identity = "".join(f"{key}_sha256={pgo.sha256(path)}\n" for key, path in
                               (("runner", runner), ("clang", clang), ("profdata", profdata)))
            (build / "host-pgo-build.identity").write_bytes(identity.encode())
            reference, training = root / "reference", root / "training"
            fixture(reference, "control")
            fixture(training, pgo.sha256(runner))
            (training / "default.profraw").write_bytes(b"profile raw")
            output = root / "host.profdata"

            def fake_merge(arguments, check):
                self.assertTrue(check)
                Path(arguments[3]).write_bytes(b"merged profile")

            with patch.object(pgo.subprocess, "run", side_effect=fake_merge), \
                 patch.object(pgo.subprocess, "check_output",
                              return_value="Total functions: 3\nMaximum function count: 10\n"):
                pgo.merge(sdk, build, reference, training, output)
                receipt = pgo.load(root / "host.profdata.json")
                self.assertEqual(receipt["profile_sha256"], pgo.sha256(output))
                self.assertEqual(receipt["build_identity"], identity)
                with self.assertRaisesRegex(ValueError, "fresh"):
                    pgo.merge(sdk, build, reference, training, output)
                (training / "gs-display.ppm").write_bytes(b"different image")
                with self.assertRaisesRegex(ValueError, "diverged"):
                    pgo.merge(sdk, build, reference, training, root / "different.profdata")

    def test_reject_bad_receipt(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "session"
            fixture(folder, "runner")
            (folder / "runner.log").write_bytes(b"truncated")
            with self.assertRaisesRegex(ValueError, "digest"):
                pgo.replay(folder)


if __name__ == "__main__":
    unittest.main()
