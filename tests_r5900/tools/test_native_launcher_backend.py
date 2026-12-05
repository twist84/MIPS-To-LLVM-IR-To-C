import sys
from pathlib import Path
from types import SimpleNamespace
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from native_launcher_backend import catalogue_lines, legacy_settings_lines, pack_names, patched_command
from unittest.mock import patch
import tempfile
import json
from ps2_live_group_control import c_live_group_control
from native_launcher_backend import (live_catalogue_lines, parse_runtime_options, unpatched_command,
                                     direct_defaults, direct_transport, direct_option_records)


class NativeLauncherBackendTests(unittest.TestCase):
    def test_direct_option_metadata(self):
        from ps2_direct_options import TOOL_OPTIONS
        for tool, groups in TOOL_OPTIONS.items():
            records = list(direct_option_records(tool))
            self.assertEqual(records[0], "MIPS_DIRECT_OPTIONS_V1")
            expected = [pack_names((group, option.name, option.kind, option.default,
                                    option.help, pack_names(option.choices)))
                        for group, options in groups.items() for option in options]
            self.assertEqual(records[1:], expected)
            wire = list(direct_transport(records))
            self.assertEqual(wire[0], "MIPS_DIRECT_ARGV_V1")
            self.assertEqual(wire[-1], "END")


    def test_catalogue_protocol(self):
        catalogue = SimpleNamespace(key="a" * 64 + ":" + "b" * 64, groups=[
            {"name": "Video 21:9", "kind": "mixed", "write_count": 198,
             "metadata": {"gsaspectratio": "21:9", "description": "A\nB"}},
        ], patch=SimpleNamespace(groups=[SimpleNamespace(name="Video 21:9",
                     writes=[SimpleNamespace(timing=0)])]))
        self.assertEqual(list(catalogue_lines(catalogue)), [
            "MIPS_PATCH_CATALOGUE_V3", catalogue.key,
            "566964656f2032313a39\tmixed\t198\t21:9\t412042\t1\t\t1", "END",
        ])
        catalogue.groups[0]["name"] = "invalid\nname"
        with self.assertRaises(ValueError):
            list(catalogue_lines(catalogue))

    def test_multiple_groups_and_modes(self):
        self.assertEqual(pack_names(["A:B", "é"]), "3:A:B2:é")
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            runner = root / "runner.exe"
            runner.touch()
            bridge = root / "bridge.dll"
            bridge.touch()
            args = SimpleNamespace(group=["Second", "First"], catalogue_key="key",
                                   runner=runner, bridge=bridge, patch_dir=root,
                                   discover_misses=64, idle_skip="1", prepare_missing=False,
                                   memcard=None)
            with patch("native_launcher_backend.preview_selection",
                       return_value={"groups": ["First", "Second"], "aspect": "16:9"}) as preview:
                for mode in ("hybrid-jit", "sparse-aot", "authenticated", "optimized"):
                    args.patch_mode = mode
                    args.prepare_missing = mode == "authenticated"
                    env = {}
                    command = patched_command(args, object(), root, env)
                    self.assertEqual(command[command.index("--mode") + 1], mode)
                    self.assertEqual([arg for arg in command if arg.startswith("--group=")],
                                     ["--group=First", "--group=Second"])
                    self.assertEqual("--bridge" in command, mode == "hybrid-jit")
                    self.assertEqual("--discover-misses" in command, mode == "hybrid-jit")
                    self.assertEqual("--idle-skip" in command, mode in ("hybrid-jit", "sparse-aot"))
                    self.assertEqual("--prepare-missing" in command, mode == "authenticated")
                    self.assertEqual(env["EE_WEBGPU_ASPECT"], "16:9")
                self.assertEqual(preview.call_count, 4)

    def test_live_metadata_requires_exact_initial_ack(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            control = c_live_group_control(root, ["A", "B"])
            with self.assertRaises(ValueError):
                list(live_catalogue_lines(control))
            (root / "groups.json").write_text(json.dumps({
                "schema": "ee-patch-groups-v1", "allowed": 1,
                "groups": [{"name": "A", "bit": 1, "kind": "executable", "reason": "OK"},
                           {"name": "B", "bit": 0, "kind": "ram", "reason": "Restart"}],
            }), encoding="utf-8")
            (root / "ack-0.txt").write_bytes(b"0\n")
            with self.assertRaises(ValueError):
                control.poll()
            (root / "ack-0.txt").write_bytes(b"1\n")
            self.assertTrue(control.poll())
            self.assertEqual(list(live_catalogue_lines(control)), [
                "MIPS_LIVE_GROUPS_V1", "1", "41\t1\texecutable\t4f4b",
                "42\t0\tram\t52657374617274", "END"])
            control.request("A", False)
            self.assertEqual((root / "request-1.txt").read_bytes(), b"0\n")
            with self.assertRaises(ValueError):
                control.request("A", True)
            (root / "ack-1.txt").write_bytes(b"0\n")
            self.assertTrue(control.poll())

    def test_runtime_options_and_unpatched_modes(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            elf = root / "SLUS_000.00"
            elf.touch()
            bridge = root / "bridge.dll"
            bridge.touch()
            args = SimpleNamespace(runtime_option=["session_mode=Quick probe",
                "pad_profile=Custom", "numeric_ps2_pad0_cross_first_poll=123",
                "numeric_max_replay_dispatches=100000", "runtime_trace_ipu=1"],
                speed="100", bridge=bridge, parent_hwnd=None)
            with patch("native_launcher_backend.game_directory", return_value=root / "generated"):
                env = {}
                command = unpatched_command(args, root, elf, env)
                self.assertIn("--quick", command)
                self.assertEqual(env["PS2_PAD0_CROSS_FIRST_POLL"], "123")
                self.assertEqual(env["MAX_REPLAY_DISPATCHES"], "100000")
                self.assertEqual(env["PS2_TRACE_IPU"], "1")
                args.runtime_option = ["unpatched_orc=1", "runtime_trace_ipu=0"]
                env = {}
                command = unpatched_command(args, root, elf, env)
                self.assertIn("--full", command)
                self.assertEqual(env["PS2_EE_JIT_LIBRARY"], str(bridge.resolve()))
                self.assertNotIn("PS2_TRACE_IPU", env)
            for invalid in (["window=2"], ["unknown=1"], ["window=1", "window=0"],
                            ["session_mode=unknown"]):
                with self.assertRaises(ValueError):
                    parse_runtime_options(invalid)

    def test_direct_transport_and_defaults(self):
        self.assertEqual(list(direct_transport(["--trace", "--trace", "C:/Games/Test"])),
                         ["MIPS_DIRECT_ARGV_V1", "2d2d7472616365", "2d2d7472616365",
                          "433a2f47616d65732f54657374", "END"])
        with self.assertRaises(ValueError):
            list(direct_transport(["bad\nargument"]))
        # Exercise the full argument builder without requiring retail game data.
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            elf = root / "SLUS_000.00"
            with patch("ps2_launcher_options.resolve_boot_elf", return_value=elf), \
                 patch("ps2_launcher_options.game_directory", return_value=root / "generated"), \
                 patch("ps2_launcher_options.game_runtime_dir", return_value=root / "runtime"):
                argv = direct_defaults(root, "Native runner")
                self.assertIn(str(elf), argv)
                self.assertIn("--gs-webgpu-window", argv)
                self.assertIn("--max-dispatches=6000000", argv)
            with patch("ps2_launcher_options.resolve_boot_elf", side_effect=ValueError("no ELF")):
                with self.assertRaises(ValueError):
                    direct_defaults(root, "Native runner")

    def test_legacy_settings_migration(self):
        lines = list(legacy_settings_lines({
            "disc": "C:/Games/Test", "resolution_scale": "4x",
            "display_aspect": "Native pixels", "deinterlace": "Bob (BFF)",
            "texture_upscale": "2x (Scale2x)", "speed": "Unlimited",
            "hybrid_discovery": "64", "hybrid_idle": False,
            "mode": "Quick probe", "numeric": {"MAX_DISPATCHES": "100000"},
            "trace_ipu": True, "diagnostics": {"Trace V0 writes": "0x0:0x20"},
        }))
        values = {key: bytes.fromhex(value).decode("utf-8")
                  for key, value in (line.split("\t", 1) for line in lines[1:-1])}
        self.assertEqual(values["disc"], "C:/Games/Test")
        self.assertEqual(values["scale"], "4")
        self.assertEqual(values["aspect"], "native")
        self.assertEqual(values["deinterlace"], "5")
        self.assertEqual(values["speed"], "0")
        self.assertEqual(values["discovery"], "64")
        self.assertEqual(values["idle_skip"], "0")
        self.assertNotIn("patch_group", values)
        self.assertEqual(values["session_mode"], "Quick probe")
        self.assertEqual(values["numeric_max_replay_dispatches"], "100000")
        self.assertEqual(values["runtime_trace_ipu"], "1")
        self.assertEqual(values["diagnostic_ps2_trace_v0"], "0x0:0x20")


if __name__ == "__main__":
    unittest.main()
