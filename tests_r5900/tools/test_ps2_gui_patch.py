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
                  "PS2_PAD0_SCRIPT": "unwanted", "PS2_IDLE_SKIP": "1",
                  "LLVM_PROFILE_FILE": "bad", "PATH": "tools"}
        env = gui.baseline_environment(Path("card.ps2"), parent)
        self.assertEqual(env["PS2_GS_PARENT_HWND"], "123")
        self.assertEqual(env["EE_WEBGPU_ASPECT_FILE"], "aspect.mode")
        self.assertEqual(env["PS2_IDLE_SKIP"], "0")
        self.assertEqual(env["PS2_MEMCARD"], "card.ps2")
        self.assertNotIn("PS2_PAD0_SCRIPT", env)
        self.assertNotIn("LLVM_PROFILE_FILE", env)
        self.assertNotIn("PS2_GS_PARENT_HWND", gui.presentation_environment(env, {}))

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
