import sys
from pathlib import Path
from types import SimpleNamespace
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from native_launcher_backend import catalogue_lines, legacy_settings_lines


class NativeLauncherBackendTests(unittest.TestCase):
    def test_catalogue_protocol(self):
        catalogue = SimpleNamespace(key="a" * 64 + ":" + "b" * 64, groups=[
            {"name": "Video 21:9", "kind": "mixed", "write_count": 198,
             "metadata": {"gsaspectratio": "21:9", "description": "A\nB"}},
        ])
        self.assertEqual(list(catalogue_lines(catalogue)), [
            "MIPS_PATCH_CATALOGUE_V1", catalogue.key,
            "566964656f2032313a39\tmixed\t198\t21:9\t412042", "END",
        ])
        catalogue.groups[0]["name"] = "invalid\nname"
        with self.assertRaises(ValueError):
            list(catalogue_lines(catalogue))

    def test_legacy_settings_migration(self):
        lines = list(legacy_settings_lines({
            "disc": "C:/Games/Test", "resolution_scale": "4x",
            "display_aspect": "Native pixels", "deinterlace": "Bob (BFF)",
            "texture_upscale": "2x (Scale2x)", "speed": "Unlimited",
            "hybrid_discovery": "64", "hybrid_idle": False,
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


if __name__ == "__main__":
    unittest.main()
