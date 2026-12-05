"""PNACH regression tests; no retail ELF required."""
import hashlib
import struct
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from common.ps2_patches import discover_pnach, parse_pnach, select_groups

FIXTURE = ROOT / "tests_r5900/fixtures/patches/DE2DF62D.pnach"


class PatchTests(unittest.TestCase):
    def test_user_fixture(self):
        data = FIXTURE.read_bytes()
        self.assertEqual(hashlib.sha256(data).hexdigest(),
                         "0f176753b66c1881216725863c91efa14ce8956e1690eb860bc3beca1fb81b14")
        patch = parse_pnach(data)
        self.assertEqual([len(g.writes) for g in patch.groups], [37, 41, 37, 9])
        self.assertEqual(patch.groups[0].metadata["gsaspectratio"], "16:9")
        self.assertTrue(all(g.metadata["author"] == "Twist." for g in patch.groups))
        self.assertEqual(select_groups(patch, []), [])
        self.assertEqual([g.name for g in patch.groups], ["Widescreen 16:9", "Widescreen 21:9", "Widescreen 32:9", "Native progressive 480p"])
        wide = select_groups(patch, [patch.groups[0].name])
        self.assertEqual([(w.address, w.value) for w in wide[:4]], [
            (0x002B1034, 0x3C033F10), (0x002B12D4, 0x3C023F10),
            (0x0040E360, 0x3C023F10), (0x0040E644, 0x3C023F10)])
        writes = select_groups(patch, [patch.groups[0].name])
        self.assertEqual(len(writes), 37)
        self.assertTrue(all(w.timing == 1 for w in writes))
        self.assertEqual(writes[4].address, 0x0019B1F4)
        self.assertEqual(writes[4].value, 0x0810A900)
        self.assertEqual(writes[27].address, 0x0042A450)
        self.assertEqual(writes[27].value, 0)
        self.assertEqual(writes[28].address, 0x002C1650)
        self.assertEqual(writes[28].value, 0x0810A915)
        overlays = wide[28:35]
        self.assertEqual([(w.address, w.width, w.value) for w in overlays], [
            (0x002C1650, 4, 0x0810A915),
            (0x002C1670, 4, 0xAE880010),
            (0x0042A454, 4, 0x3C044380),
            (0x0042A458, 4, 0x3C0443AB),
            (0x0042A45C, 4, 0x3C08C2AC),
            (0x0042A460, 4, 0x080B0596),
            (0x0042A464, 4, 0)])
        self.assertEqual([(w.address, w.width, w.value, w.timing) for w in wide[35:]], [
            (0x00114018, 4, 0x24940040, 1),
            (0x00114028, 4, 0x24D2FFC0, 1)])
        self.assertNotIn("No Interlacing", [g.name for g in patch.groups])
        with self.assertRaises(ValueError):
            select_groups(patch, ["No Interlacing"])
        progressive = select_groups(patch, ["Native progressive 480p"])
        self.assertEqual([(w.address, w.width, w.value, w.timing) for w in progressive], [
            (0x00106810, 4, 0x24020002, 0),
            (0x0010681C, 4, 0xAC6230F0, 0),
            (0x00106824, 4, 0xAC603148, 0),
            (0x00199BF4, 4, 0x24040002, 0),
            (0x00199C08, 4, 0x24040002, 0),
            (0x00106814, 4, 0x24040200, 0),
            (0x001064B0, 4, 0, 0),
            (0x001058D8, 4, 0x24030001, 0),
            (0x001055D0, 4, 0x240403FF, 0)])
        combined = select_groups(patch, [patch.groups[0].name, patch.groups[-1].name])
        self.assertEqual(len(combined), 46)
        self.assertEqual(sum(w.timing == 0 for w in combined), 9)
        self.assertFalse(any(w.address == 0x00104FD0 for w in combined))
        self.assertFalse(any(0x00104C68 <= w.address < 0x00104C70 for w in writes))

    def test_ultrawide_fixture(self):
        patch = parse_pnach(FIXTURE.read_bytes())
        for ratio, count, camera, scale, inset, pos, fade in (
                ("21:9", 41, 0x3EDB, 0x3F12, 110, 0x0042A444, 0x0042A464),
                ("32:9", 37, 0x3E90, 0x3EC0, 160, 0x0042A43C, 0x0042A454)):
            name = "Widescreen " + ratio
            with self.subTest(ratio=ratio):
                group = next(g for g in patch.groups if g.name == name)
                self.assertEqual(group.metadata["gsaspectratio"], ratio)
                writes = select_groups(patch, [name])
                self.assertEqual(len(writes), count)
                self.assertTrue(all(w.timing == 1 and w.width == 4 for w in writes))
                words = {w.address: w.value for w in writes}
                self.assertEqual(words[0x002B1034], 0x3C030000 | camera)
                self.assertEqual(words[0x0042A404], 0x3C010000 | scale)
                self.assertEqual(words[0x0019A148], 0x0C000000 | (pos >> 2))
                self.assertEqual(words[0x002C1650], 0x08000000 | (fade >> 2))
                self.assertEqual(words[0x00114018], 0x24940000 | inset)
                self.assertEqual(words[0x00114028], 0x24D20000 | (-inset & 0xFFFF))
                self.assertEqual(len(select_groups(patch, [name, "Native progressive 480p"])), count + 9)
                with self.assertRaisesRegex(ValueError, "conflicting aspect"):
                    select_groups(patch, [name, "Widescreen 16:9"])
        with self.assertRaisesRegex(ValueError, "conflicting aspect"):
            select_groups(patch, ["Widescreen 21:9", "Widescreen 32:9"])

    def test_pcsx2_edge_hud_fixture(self):
        path = ROOT / "tests_r5900/fixtures/pcsx2/SLUS-21442_DE2DF62D.pnach"
        patch = parse_pnach(path.read_bytes())
        baseline = parse_pnach(FIXTURE.read_bytes())
        self.assertEqual([g.name for g in patch.groups], [g.name for g in baseline.groups])
        self.assertEqual([len(g.writes) for g in patch.groups], [178, 180, 184, 9])
        for ratio, count, health, sprite_offset, frame_jump in (
                ("16:9", 178, 0x0166FFD0, 0x3C09C280, 0x0810A91A),
                ("21:9", 180, 0x01B6FF80, 0x3C09C310, 0x080B40B5),
                ("32:9", 184, 0x0266FED0, 0x3C09C3A0, 0x0810A91A)):
            with self.subTest(ratio=ratio):
                name = "Widescreen " + ratio
                writes = select_groups(patch, [name, "Native progressive 480p"])
                actual = {w.address: (w.value, w.timing, w.width) for w in writes}
                self.assertEqual(len(actual), count + 9)
                for w in select_groups(baseline, [name, "Native progressive 480p"]):
                    self.assertEqual(actual[w.address], (w.value, w.timing, w.width))
                self.assertEqual(actual[0x004FD410], (health, 1, 4))
                self.assertEqual(actual[0x002D0290], (sprite_offset, 1, 4))
                # Exact ordered address/value digest of the PCSX2-tested gauge fixture.
                gauge_addresses = (
                    0x0049CFC0, 0x0049CFC4, 0x0049CFC8, 0x0049CFCC, 0x0049CFD0, 0x0049CFE0,
                    0x0049CFE4, 0x0049CFE8, 0x0049CFEC, 0x0049CFF0, 0x0049CFF4, 0x0049D000,
                    0x0049D004, 0x0049D008, 0x0049D00C, 0x0049D010, 0x0049D014, 0x0049D018,
                    0x0049D01C, 0x0049D020, 0x0049D024, 0x0049D028, 0x0049D02C, 0x0049D030,
                    0x0049D034, 0x0049D038, 0x0049D03C, 0x0049D040, 0x0049D044, 0x0049D048,
                    0x0049D04C, 0x004FD420, 0x004FD428, 0x004FD42C,
                )
                gauge_words = []
                for address in gauge_addresses:
                    value, timing, width = actual[address]
                    self.assertEqual((timing, width), (1, 4))
                    gauge_words.append(struct.pack("<II", address, value))
                self.assertEqual(hashlib.sha256(b"".join(gauge_words)).hexdigest(), {
                    "16:9": "6f17d6d0e35ad4cdc3e9dac03de4acf6bb8362b9b2f4dca34bea5bc161964fcd",
                    "21:9": "baaa92534303b879df51effd870847459d6539fac6a6515809938fc8d9212228",
                    "32:9": "40036a17c0939b78c9946f32d682219aba4f1db5f00cd4dde275e2834d67de7f",
                }[ratio])
                offset = {"16:9": 64, "21:9": 144, "32:9": 320}[ratio]
                for address, x in ((0x002E6894, 38 - offset),
                                   (0x002E68A0, 318 + offset)):
                    bits = struct.unpack("<I", struct.pack("<f", x))[0]
                    # The validated single LUI truncates the 32:9 right anchor
                    # from 638 to 636; do not change the tested instruction.
                    self.assertLessEqual(abs(x - struct.unpack("<f", struct.pack("<I", bits & 0xFFFF0000))[0]), 2)
                    self.assertEqual(actual[address], (0x3C020000 | (bits >> 16), 1, 4))
                if ratio != "16:9":
                    for address, origin in ((0x005D41A0, 30 - offset),
                                            (0x005D41A8, 264 + offset),
                                            (0x004939A0, 23 - offset),
                                            (0x004939A8, 270 + offset)):
                        word = struct.unpack("<I", struct.pack("<f", origin))[0]
                        self.assertEqual(actual[address], (word, 1, 4))
                self.assertEqual(actual[0x002CE694], (frame_jump, 1, 4))
                self.assertEqual(actual[0x002D02CC], (0x03E00008, 1, 4))
                if ratio == "21:9":
                    self.assertEqual(actual[0x002D02D4], (0xC480027C, 1, 4))
                    self.assertEqual(actual[0x002D02E4], (0x080B39A7, 1, 4))
                else:
                    self.assertEqual(actual[0x0042A468], (0xC480027C, 1, 4))
                if ratio != "16:9":
                    with self.assertRaisesRegex(ValueError, "conflicting aspect"):
                        select_groups(patch, [name, "Widescreen 16:9"])

    def test_pcsx2_consolidated_progressive_fixture(self):
        path = ROOT / "tests_r5900/fixtures/pcsx2/progressive/SLUS-21442_DE2DF62D.pnach"
        data = path.read_bytes()
        self.assertEqual(hashlib.sha256(data).hexdigest(),
                         "09510c3915cbad80f95cecbb20c0dec33a219f6fe76ed366c3d89ea778df52f3")
        patch = parse_pnach(data)
        expected = (
            ("512x448", "4:3", 9, 9, "5dfbae00ac0a7a2f71761f4e1e6ba4159b54679212fc91535093c9565fc4a342"),
            ("512x448", "16:9", 187, 9, "6dd53ad6dd6fb7246e9ccc08ed0169d42378b83f4495cf22d79e15bc76fb18e2"),
            ("512x448", "21:9", 189, 9, "8d9436795e86e09d124345a4eff9173c441555b776162bc66abc6c9d84e521bd"),
            ("512x448", "32:9", 193, 9, "8fc1f487bfab6cb70f37654f9188535aeccee08f3604a1de975490168f5a9a65"),
            ("640x480", "4:3", 48, 12, "c3e11b08aa9ad5387bc7c30b8cb4e950374a20b0e61f00b8d5b91fe26655dd70"),
            ("640x480", "16:9", 192, 12, "1e28eef4eca3516a0b5cd4cb6ccbd5bb2aa15bba808f4206fad979483e22c72d"),
            ("640x480", "21:9", 198, 12, "783407898cc6566d1394de2fef3b9e4b056fc2f53bab1e397eb5e3233316b812"),
            ("640x480", "32:9", 198, 12, "2ceea6cb835b924f88aa4af653c9d6fb02dbb88b70844eac8f5bc067718e2b08"),
        )
        names = [f"Native progressive {resolution} - {ratio}"
                 for resolution, ratio, _, _, _ in expected]
        self.assertEqual([g.name for g in patch.groups], names)
        previous = parse_pnach((ROOT / "tests_r5900/fixtures/pcsx2/SLUS-21442_DE2DF62D.pnach").read_bytes())
        for group, (resolution, ratio, count, boot_count, digest) in zip(patch.groups, expected):
            with self.subTest(resolution=resolution, ratio=ratio):
                self.assertEqual(group.metadata["gsaspectratio"], ratio)
                writes = select_groups(patch, [group.name])
                self.assertEqual(len(writes), count)
                self.assertEqual(sum(w.timing == 0 for w in writes), boot_count)
                self.assertTrue(all(w.width == 4 and w.timing in (0, 1) for w in writes))
                rows = "\n".join(f"patch={w.timing},EE,{w.address | 0x20000000:08X},extended,{w.value:08X}"
                                 for w in writes)
                self.assertEqual(hashlib.sha256(rows.encode("ascii")).hexdigest(), digest)
                self.assertFalse(any(w.address in (0x00105D54, 0x00105D60) for w in writes))
                if resolution == "512x448":
                    selected = ["Native progressive 480p"]
                    if ratio != "4:3":
                        selected.append("Widescreen " + ratio)
                    def words(items):
                        return {(w.address, w.timing, w.width, w.value) for w in items}
                    self.assertEqual(words(writes), words(select_groups(previous, selected)))
        self.assertEqual(sum(len(group.writes) for group in patch.groups), 1214)
        for i, first in enumerate(names):
            for second in names[i + 1:]:
                with self.subTest(first=first, second=second), self.assertRaises(ValueError):
                    select_groups(patch, [first, second])
        # All individual writes have inline assembly or data annotations.
        lines = [line for line in data.decode("utf-8").splitlines()
                 if line.startswith("patch=")]
        self.assertEqual(len(lines), 1214)
        self.assertTrue(all("// " in line and " - " in line for line in lines))
        self.assertEqual(len({line.index("//") for line in lines}), 1)
        self.assertEqual(len({line.index(" - ", line.index("//")) for line in lines}), 1)

    def test_reject_unsupported(self):
        for line in (
                "patch=1,IOP,20000000,extended,00000000",
                "patch=1,EE,D0000000,extended,00000000",
                "patch=1,EE,22000000,extended,00000000",
                "patch=1,EE,20000000,extended,100000000",
                "patch=3,EE,20000000,extended,00000000",
                "patch=1,EE,20000000,extended",
                "unknown=anything"):
            with self.subTest(line=line), self.assertRaises(ValueError):
                parse_pnach(("[test]\n" + line).encode())

    def test_typed_writes_and_disabled_groups(self):
        patch = parse_pnach(b"[byte]\npatch=1,EE,00000003,extended,00000006\n"
                            b"[half]\npatch=1,EE,10000004,extended,000000ff\n"
                            b"[direct]\npatch=1,EE,20000004,word,12345678\n"
                            b"[unaligned]\npatch=1,EE,20000006,extended,12345678\n"
                            b"[disabled]\n//patch=1,EE,20000008,extended,12345678\n")
        self.assertEqual([(w.address, w.width, w.value) for w in
                          select_groups(patch, ["byte", "half"])], [(3, 1, 6), (4, 2, 255)])
        self.assertEqual(select_groups(patch, ["direct"])[0].address, 4)
        self.assertEqual(select_groups(patch, ["unaligned"])[0].address, 6)
        self.assertEqual(patch.groups[-1].writes, [])
        for names in (["half", "direct"], ["direct", "unaligned"], ["disabled"]):
            with self.subTest(names=names), self.assertRaises(ValueError):
                select_groups(patch, names)
        for text in ("00000000,extended,00000100", "10000000,extended,00010000",
                     "01ffffff,word,00000000", "22000000,word,00000000",
                     "80000000,word,00000000"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                parse_pnach(("[bad]\npatch=1,EE," + text).encode())

    def test_selection_conflicts(self):
        patch = parse_pnach(b"[a]\npatch=0,EE,20000004,extended,00000001\n"
                            b"[b]\npatch=2,EE,20000004,extended,00000002\n")
        self.assertEqual(select_groups(patch, ["a"])[0].timing, 0)
        self.assertEqual(select_groups(patch, ["b"])[0].timing, 2)
        for selection in (["a", "b"], ["unknown"], ["a", "a"]):
            with self.subTest(selection=selection), self.assertRaises(ValueError):
                select_groups(patch, selection)

    def test_discovery_and_read_only_cli(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            elf = root / "test.elf"
            original = bytes.fromhex("2df62dde")  # Little-endian CRC DE2DF62D.
            elf.write_bytes(original)
            patches = root / "patches"
            patches.mkdir()
            path = patches / "de2df62d.PNACH"
            data = FIXTURE.read_bytes()
            path.write_bytes(data)
            self.assertEqual(discover_pnach(patches, "DE2DF62D"), path)
            self.assertIsNone(discover_pnach(patches, "00000000"))
            command = [sys.executable, str(ROOT / "tools_r5900/inspect_ps2_patches.py"),
                       str(elf), "--patch-dir", str(patches)]
            report = json.loads(subprocess.check_output(command))
            self.assertFalse(report["applied"])
            self.assertEqual(report["writes"], [])
            report = json.loads(subprocess.check_output(command + [
                "--group", "Widescreen 16:9"]))
            self.assertEqual(len(report["writes"]), 37)
            self.assertEqual(elf.read_bytes(), original)
            self.assertEqual(path.read_bytes(), data)
            self.assertEqual(set(root.iterdir()), {elf, patches})
            self.assertEqual(set(patches.iterdir()), {path})


if __name__ == "__main__":
    unittest.main()
