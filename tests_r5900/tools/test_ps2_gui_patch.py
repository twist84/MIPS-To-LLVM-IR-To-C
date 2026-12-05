"""Headless GUI patch launch boundary tests."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
import launch_ps2_gui_patch as gui
import prepare_ps2_gui_patch as prep


class GuiPatchTests(unittest.TestCase):
    def test_run_resolves_boot_and_rejects_stale_catalogue(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            disc = root / "disc"
            disc.mkdir()
            elf = disc / "SLUS_214.42"
            elf.write_bytes(b"fixture")
            (disc / "SYSTEM.CNF").write_text(
                "BOOT2 = cdrom0:\\SLUS_214.42;1\n", encoding="ascii")
            args = SimpleNamespace(disc_folder=disc, patch_dir=root, catalogue_key="stale")
            with patch.object(gui, "inspect_catalogue", return_value=None) as inspect, \
                    patch.object(gui.subprocess, "run") as execute:
                with self.assertRaisesRegex(ValueError, "ELF/PNACH changed"):
                    gui.run(args)
                inspect.assert_called_once_with(elf, root)
                execute.assert_not_called()

    def test_authenticated_run_reaches_runner(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            disc = root / "disc"
            disc.mkdir()
            elf = disc / "SLUS_214.42"
            elf.write_bytes(b"fixture")
            (disc / "SYSTEM.CNF").write_text(
                "BOOT2 = cdrom0:\\SLUS_214.42;1\n", encoding="ascii")
            runner = root / "runner.exe"
            runner.write_bytes(b"runner")
            catalogue = SimpleNamespace(key="exact", game="fixture",
                                        patch=SimpleNamespace(groups=[]))
            pair = root / "pair"
            generation = root / "matched"
            args = SimpleNamespace(disc_folder=disc, patch_dir=root, catalogue_key="exact",
                                   group=["code", "ram"], memcard=None, mode="authenticated",
                                   runner=runner, prepare_missing=False)
            receipt = {"pair": "accepted"}

            def execute(command, *, env, check):
                self.assertEqual(command[0], str(runner))
                self.assertIn("--patch-vsync-library=" + str(pair / "projected" / gui.runtime.pub.LIB), command)
                plan_arg = next(arg for arg in command if arg.startswith("--patch-data-vsync-plan="))
                self.assertEqual(Path(plan_arg.split("=", 1)[1]).read_bytes(), b"plan")
                self.assertFalse(check)
                return SimpleNamespace(returncode=0)

            with patch.object(gui, "GENERATED_DIR", root), \
                    patch.object(gui, "inspect_catalogue", return_value=catalogue), \
                    patch.object(gui, "split_selection", return_value=(["code"], ["ram"])), \
                    patch.object(gui, "select_pair", return_value=(pair, generation, b"plan", receipt)), \
                    patch.object(gui, "authenticate_selection", return_value=(b"plan", receipt)), \
                    patch.object(gui.subprocess, "run", side_effect=execute) as launch:
                self.assertEqual(gui.run(args), 0)
                launch.assert_called_once()

    def test_hybrid_commands_and_refusals(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            bridge = root / "bridge.dll"
            bridge.touch()
            args = SimpleNamespace(mode="hybrid-jit", catalogue_key="expected",
                                   prepare_missing=False, bridge=bridge, discover_misses=8,
                                   toggle_field=[], data_toggle_field=[], idle_skip=True)
            def command(code, ram):
                return gui.hybrid_command(args, root / "game.elf", root, root,
                                          root / "runner.exe", root / "card.ps2", code, ram)
            jit = command(["code", "UI"], ["ram"])
            self.assertEqual(Path(jit[1]).name, "prepare_ee_patch_jit.py")
            self.assertIn("--catalogue-key", jit)
            self.assertIn("expected", jit)
            self.assertIn("--allow-injected", jit)
            self.assertIn("--cache-stage", jit)
            self.assertIn("--cache-native", jit)
            self.assertIn("--partition-mixed", jit)
            self.assertIn("--allow-jump-tables", jit)
            self.assertIn("--data-group=ram", jit)
            self.assertIn("--group=UI", jit)
            self.assertIn("--discover-misses", jit)
            self.assertNotIn("--use-overlay", jit)
            args.toggle_field = [600, 1200]
            with self.assertRaisesRegex(ValueError, "isolated"):
                command(["code"], ["ram"])
            args.discover_misses = 0
            jit = command(["code"], [])
            self.assertNotIn("--allow-injected", jit)
            self.assertEqual(jit.count("--toggle-field"), 2)
            args.mode, args.bridge = "sparse-aot", None
            aot = command(["code"], [])
            self.assertIn("--use-overlay", aot)
            self.assertNotIn("--bridge", aot)
            self.assertNotIn("--cache-native", aot)
            self.assertNotIn("--allow-injected", aot)
            with self.assertRaisesRegex(ValueError, "executable-only"):
                command(["code"], ["ram"])
            args.toggle_field = []
            args.live_control_kind, args.live_control_dir = "executable", root / "control"
            live = command(["code"], [])
            self.assertIn("--live-control-kind", live)
            self.assertIn("executable", live)
            self.assertNotIn("--allow-injected", live)
            args.discover_misses = 1
            with self.assertRaisesRegex(ValueError, "Live control"):
                command(["code"], [])
            args.live_control_kind, args.live_control_dir = None, None
            with self.assertRaisesRegex(ValueError, "executable-only"):
                command(["code"], [])
            with self.assertRaisesRegex(ValueError, "executable selection"):
                command([], ["ram"])

    def test_hybrid_run_never_selects_full_pair(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            elf, runner = root / "game.elf", root / "runner.exe"
            elf.touch()
            runner.touch()
            args = SimpleNamespace(disc_folder=root, patch_dir=root, catalogue_key="exact",
                                   group=["code"], memcard=None, mode="sparse-aot",
                                   runner=runner, prepare_missing=False, bridge=None,
                                   discover_misses=0, toggle_field=[], data_toggle_field=[],
                                   idle_skip=True)
            catalogue = SimpleNamespace(key="exact", game="fixture",
                                        patch=SimpleNamespace(groups=[]))
            with patch.object(gui, "resolve_boot_elf", return_value=elf), \
                    patch.object(gui, "GENERATED_DIR", root), \
                    patch.object(gui, "inspect_catalogue", return_value=catalogue), \
                    patch.object(gui, "split_selection", return_value=(["code"], [])), \
                    patch.object(gui, "select_pair") as full, \
                    patch.object(gui.subprocess, "run", return_value=SimpleNamespace(returncode=3)) as launch:
                self.assertEqual(gui.run(args), 3)
                full.assert_not_called()
                self.assertIn("--use-overlay", launch.call_args.args[0])
                self.assertFalse(launch.call_args.kwargs["check"])

    def test_generation_reuse(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            key = "a" * 64
            candidate = root / ("matched-" + key[:24])
            candidate.mkdir()
            with patch.object(prep.publication, "validate_generation", return_value=({}, {}, {"key": key})):
                self.assertEqual(prep.existing_generation(root, root, root, root, root, root, root), candidate)
            with patch.object(prep.publication, "validate_generation", side_effect=ValueError("bad")):
                self.assertIsNone(prep.existing_generation(root, root, root, root, root, root, root))
            with patch.object(prep.refresh, "control_receipt", return_value=({}, "digest")):
                self.assertEqual(prep.compatible_control(root, {}), candidate)
            with patch.object(prep.refresh, "control_receipt", side_effect=ValueError("bad")):
                self.assertIsNone(prep.compatible_control(root, {}))

    def test_selection_partition(self):
        catalogue = SimpleNamespace(groups=[{"name": "code", "kind": "executable"},
                                             {"name": "data", "kind": "ram"},
                                             {"name": "mixed", "kind": "mixed"}])
        with patch.object(gui, "preview_selection", side_effect=lambda c, names: {"groups": names}):
            self.assertEqual(gui.split_selection(catalogue, ["code", "data"]), (["code"], ["data"]))
            self.assertEqual(gui.split_selection(catalogue, ["data"]), ([], ["data"]))
            self.assertEqual(gui.split_selection(catalogue, ["code"]), (["code"], []))
            self.assertEqual(gui.split_selection(catalogue, ["mixed"], allow_mixed=True), (["mixed"], []))
            for names in ([], ["mixed"]):
                with self.assertRaises(ValueError):
                    gui.split_selection(catalogue, names)

    def test_commands(self):
        runner, pair, data, disc = map(Path, ("runner.exe", "pair", "data.txt", "disc"))
        code = gui.command_for(runner, pair, None, disc, ["code"])
        self.assertFalse(any(a.startswith("--patch-data-vsync-plan=") for a in code))
        self.assertTrue(any(a.startswith("--patch-vsync-library=") for a in code))
        ram = gui.command_for(runner, pair, data, disc, [])
        self.assertIn("--patch-data-vsync-plan=data.txt", ram)
        self.assertFalse(any(a.startswith("--patch-vsync-library=") for a in ram))
        both = gui.command_for(runner, pair, data, disc, ["code"], (Path("a.dll"), Path("b.dll")))
        self.assertEqual(both[2], "a.dll")
        self.assertIn("--patch-vsync-library=b.dll", both)
        self.assertIn("--memcard-discard-writes", both)
        self.assertIn("--gs-webgpu-window", both)
        self.assertIn("--ee-clock=reference-compat", both)
        with self.assertRaises(ValueError):
            gui.command_for(runner, pair, None, disc, ["code"], (Path("a.dll"), Path("b.dll")))

    def test_environment(self):
        parent = {"PS2_GS_PARENT_HWND": "123", "EE_WEBGPU_ASPECT_FILE": "aspect.mode",
                  "PS2_SCALE": "3", "PS2_TEXTURE_UPSCALE": "2",
                  "PS2_PAD0_SCRIPT": "unwanted", "PS2_IDLE_SKIP": "1",
                  "LLVM_PROFILE_FILE": "bad", "PATH": "tools"}
        env = gui.baseline_environment(Path("card.ps2"), parent)
        self.assertEqual(env["PS2_GS_PARENT_HWND"], "123")
        self.assertEqual(env["EE_WEBGPU_ASPECT_FILE"], "aspect.mode")
        self.assertEqual(env["PS2_SCALE"], "3")
        self.assertEqual(env["PS2_TEXTURE_UPSCALE"], "2")
        self.assertEqual(env["PS2_IDLE_SKIP"], "0")
        self.assertEqual(env["PS2_MEMCARD"], "card.ps2")
        self.assertNotIn("PS2_PAD0_SCRIPT", env)
        self.assertNotIn("LLVM_PROFILE_FILE", env)
        self.assertNotIn("PS2_GS_PARENT_HWND", gui.presentation_environment(env, {}))
        self.assertNotIn("PS2_SCALE", env)
        self.assertNotIn("PS2_TEXTURE_UPSCALE", env)

    def test_missing_pair_is_distinct_from_failed_authentication(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            with self.assertRaises(gui.NoPreparedPair):
                gui.select_pair(root, root, root, None, ["code"], [], root)
            with patch.object(gui, "candidate_records", return_value=[(root, root)]), \
                    patch.object(gui, "authenticate_selection", side_effect=ValueError("invalid receipt")):
                with self.assertRaisesRegex(ValueError, "invalid receipt") as error:
                    gui.select_pair(root, root, root, None, ["code"], [], root)
                self.assertNotIsInstance(error.exception, gui.NoPreparedPair)

    def test_matching_pairs_and_no_fallback(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            key = "a" * 64
            matched = root / ("matched-" + key[:24])
            matched.mkdir()
            catalogue = SimpleNamespace(identity={"sha256": "elf"}, patch=SimpleNamespace(sha256="patch"))
            for name, groups in (("runtime-pair-a", ["other"]), ("runtime-pair-b", ["code"])):
                pair = root / name
                pair.mkdir()
                (pair / "runtime-pair.json").write_text(json.dumps({"inputs": {
                    "generation": key, "projection": {"original_elf": catalogue.identity,
                    "patch_sha256": "patch", "groups": groups}}}), encoding="utf-8")
            found = list(gui.candidate_records(root, catalogue, ["code"]))
            self.assertEqual(found, [(root / "runtime-pair-b", matched)])
            with patch.object(gui, "authenticate_selection", return_value=(b"plan", {"pair": "accepted"})):
                self.assertEqual(gui.select_pair(root, root, root, catalogue, ["code"], ["data"], root,
                                                {"pair": "accepted"})[:2], found[0])
                with self.assertRaises(ValueError):
                    gui.select_pair(root, root, root, catalogue, ["code"], ["data"], root,
                                    {"pair": "different"})
            with patch.object(gui, "authenticate_selection", side_effect=ValueError("tampered")):
                with self.assertRaisesRegex(ValueError, "tampered"):
                    gui.select_pair(root, root, root, catalogue, ["code"], [], root)


if __name__ == "__main__":
    unittest.main()
