import sys
from pathlib import Path
from types import SimpleNamespace
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from native_launcher_backend import catalogue_lines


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


if __name__ == "__main__":
    unittest.main()
