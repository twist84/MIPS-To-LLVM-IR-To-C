"""Read-only patch catalogue tests; no GUI or game assets required."""
from pathlib import Path
import tempfile
import unittest

from test_elf_patch_projection import fixture
from ps2_patch_catalogue import (inspect_catalogue, preview_selection, sanitize_selections,
                                 partition_mixed_selection)
from r5900_layout import game_identity


class CatalogueTests(unittest.TestCase):
    def test_catalogue_and_preview(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            elf = root / "game.elf"
            original = fixture()
            elf.write_bytes(original)
            _, identity = game_identity(elf)
            self.assertIsNone(inspect_catalogue(elf, root))
            path = root / (identity["crc"] + ".pnach")
            raw = (b"[code]\nauthor=Author\ndescription=Description\ngsaspectratio=16:9\n"
                   b"patch=1,EE,00100004,word,00000000\n"
                   b"[data]\npatch=1,EE,00100021,byte,000000AA\n"
                   b"[mixed]\npatch=1,EE,00100008,word,00000000\n"
                   b"patch=1,EE,00100024,word,00000000\n"
                   b"[empty]\n//patch=1,EE,00100008,word,00000000\n"
                   b"[boot]\npatch=0,EE,0010000C,word,00000000\n"
                   b"[timing]\npatch=0,EE,00100028,word,00000000\n"
                   b"[overlap]\npatch=1,EE,00100021,byte,000000BB\n")
            path.write_bytes(raw)
            catalogue = inspect_catalogue(elf, root)
            self.assertEqual([row["kind"] for row in catalogue.groups],
                             ["executable", "ram", "mixed", "empty", "executable", "review", "ram"])
            self.assertEqual(catalogue.groups[0]["metadata"]["author"], "Author")
            self.assertEqual(preview_selection(catalogue, ["data", "code"]),
                             {"groups": ["code", "data"], "aspect": "16:9",
                              "runtime_launch_allowed": False})
            code, ram, mixed = partition_mixed_selection(original, catalogue.patch, ["mixed"], [])
            self.assertEqual(code.sha256, catalogue.patch.sha256)
            self.assertEqual([g.name for g in code.groups], ["mixed"])
            self.assertEqual([w.address for w in code.groups[0].writes], [0x00100008])
            self.assertEqual([w.address for w in ram], [0x00100024])
            self.assertEqual(mixed, ["mixed"])
            with self.assertRaises(ValueError):
                partition_mixed_selection(original, catalogue.patch, ["mixed"], ["mixed"])
            with self.assertRaises(ValueError):
                partition_mixed_selection(original, catalogue.patch, ["timing"], [])
            self.assertEqual(preview_selection(catalogue, [])["groups"], [])
            self.assertEqual(preview_selection(catalogue, ["boot"])["groups"], ["boot"])
            for names in (["empty"], ["timing"], ["missing"], ["data", "overlap"], ["code", "code"]):
                with self.subTest(names=names), self.assertRaises(ValueError):
                    preview_selection(catalogue, names)
            self.assertEqual(elf.read_bytes(), original)
            self.assertEqual(path.read_bytes(), raw)
            key = catalogue.key
            self.assertEqual(sanitize_selections({key: ["code"], "invalid": ["data"]}), {key: ["code"]})
            self.assertEqual(sanitize_selections({key: ["code", "code"]}), {})
            path.write_bytes(raw + b"// changed\n")
            self.assertNotEqual(inspect_catalogue(elf, root).key, key)
            path.write_bytes(raw + b"patch=1,IOP,00100000,word,00000000\n")
            with self.assertRaises(ValueError):
                inspect_catalogue(elf, root)

    def test_conflicting_video_modes(self):
        from ps2_patch_catalogue import incompatible_video_groups, preview_selection
        self.assertIn("No Interlacing", incompatible_video_groups("Native progressive 480p"))
        self.assertIn("Native progressive 480p", incompatible_video_groups("No Interlacing"))
        self.assertEqual(incompatible_video_groups("Widescreen"), ())
        self.assertEqual(incompatible_video_groups("Widescreen 21:9")[:2], ("Widescreen 16:9", "Widescreen 32:9"))
        for name in ("Native progressive 640x480 - Widescreen 21:9",
                     "Native progressive 640x480 - 21:9"):
            self.assertIn("Native progressive 512x448 - 21:9", incompatible_video_groups(name))
            with self.assertRaisesRegex(ValueError, "mutually exclusive"):
                preview_selection(None, [name, "Native progressive 640x480 - 4:3"])
        with self.assertRaisesRegex(ValueError, "mutually exclusive"):
            preview_selection(None, ["Widescreen 21:9", "Widescreen 32:9"])
        with self.assertRaisesRegex(ValueError, "mutually exclusive"):
            preview_selection(None, ["Native progressive 480p", "No Interlacing"])
        with self.assertRaisesRegex(ValueError, "mutually exclusive"):
            preview_selection(None, ["Native progressive 480p - Experimental", "No Interlacing"])


if __name__ == "__main__":
    unittest.main()
