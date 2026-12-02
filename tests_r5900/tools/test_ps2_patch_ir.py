"""Static projection authentication and IR comparison regressions."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from compare_ps2_patch_ir import authenticate_projection, comparison_key, inventory_delta, owners
from project_ps2_patches import identity
from test_elf_patch_projection import fixture
from common.elf_patch_projection import project_words
from common.ps2_patches import parse_pnach, select_groups


class PatchIRTests(unittest.TestCase):
    def test_inventory_delta(self):
        self.assertEqual(inventory_delta({"a": "1", "b": "2", "c": "3"},
                                         {"a": "1", "b": "9", "d": "4"}),
                         {"unchanged": ["a"], "changed": ["b"],
                          "added": ["d"], "removed": ["c"]})

    def test_owners(self):
        meta = {"functions": [
            {"ir_path": "a.ll", "block_pcs": ["0x100004", "0x100004"]},
            {"ir_path": "b.ll", "block_pcs": ["0x100004"]}]}
        self.assertEqual(owners(meta, ["0x00100004", "0x00100008"]),
                         {"0x00100004": ["a.ll", "b.ll"], "0x00100008": []})

    def test_authenticated_projection_and_crc_collision(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            elf = root / "game.elf"
            data = fixture()
            elf.write_bytes(data)
            patches = root / "patches"
            patches.mkdir()
            raw = (b"[wide]\npatch=1,EE,20100004,extended,3C033F10\n"
                   b"patch=1,EE,20100008,extended,00000050\n")
            patch_path = patches / (identity(data)["crc"] + ".pnach")
            patch_path.write_bytes(raw)
            patch = parse_pnach(raw)
            projected, rows = project_words(data, select_groups(patch, ["wide"]))
            self.assertEqual(identity(data)["crc"], identity(projected)["crc"])
            self.assertNotEqual(identity(data)["sha256"], identity(projected)["sha256"])
            projection = root / "projection"
            projection.mkdir()
            receipt = {"schema": "ps2-static-patch-projection-v1",
                       "original_elf": identity(data), "patch_sha256": patch.sha256,
                       "groups": ["wide"], "writes": rows, "projectable": True,
                       "projected": True, "runtime_timing_implemented": False,
                       "projected_elf": identity(projected)}
            marker = projection / "projection.json"
            marker.write_text(json.dumps(receipt), encoding="utf-8")
            image = projection / "patched.elf"
            image.write_bytes(projected)
            _, actual = authenticate_projection(elf, patches, projection)
            self.assertEqual(receipt, actual)
            key = comparison_key(actual, "a", {"source": "b"})
            self.assertNotEqual(key, comparison_key(actual, "c", {"source": "b"}))
            self.assertNotEqual(key, comparison_key(actual, "a", {"source": "c"}))
            self.assertNotEqual(key, comparison_key({**actual, "groups": ["other"]},
                                                    "a", {"source": "b"}))
            image.write_bytes(data)
            with self.assertRaises(ValueError):
                authenticate_projection(elf, patches, projection)
            image.write_bytes(projected)
            marker.write_text(json.dumps({**receipt, "runtime_timing_implemented": True}),
                              encoding="utf-8")
            with self.assertRaises(ValueError):
                authenticate_projection(elf, patches, projection)
            marker.write_text(json.dumps(receipt), encoding="utf-8")
            patch_path.write_bytes(raw + b"// modified\n")
            with self.assertRaises(ValueError):
                authenticate_projection(elf, patches, projection)


if __name__ == "__main__":
    unittest.main()
