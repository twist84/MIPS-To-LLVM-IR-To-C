"""Synthetic ELF projection tests, without game assets."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from common.elf_patch_projection import analyze_projection, project_words, normalize_executable_writes
from common.ps2_patches import PatchWrite
sys.path.insert(0, str(ROOT / "tools_r5900"))
from r5900_layout import pcsx2_crc


def fixture(extra=()):
    data = bytearray(0x200)
    data[:7] = b"\x7fELF\x01\x01\x01"
    segments = [(1, 0x100, 0x100000, 0x100000, 0x20, 0x40, 5, 4), *extra]
    struct.pack_into("<HHIIIIIHHHHHH", data, 16, 2, 8, 1, 0x100000, 52,
                     0, 0, 52, 32, len(segments), 0, 0, 0)
    for index, segment in enumerate(segments):
        struct.pack_into("<IIIIIIII", data, 52 + index * 32, *segment)
    struct.pack_into("<I", data, 0x104, 0x3c033f40)
    return bytes(data)


def write(address, value=0x3c033f10):
    return PatchWrite(1, address, value, 1)


class ProjectionTests(unittest.TestCase):
    def test_exact_bytes_and_receipt(self):
        original = fixture()
        writes = [write(0x100004), write(0x100010, 0x08100000)]
        projected, rows = project_words(original, writes)
        expected = bytearray(original)
        struct.pack_into("<I", expected, 0x104, writes[0].value)
        struct.pack_into("<I", expected, 0x110, writes[1].value)
        self.assertEqual(projected, bytes(expected))
        self.assertEqual(rows[0]["old_word"], "0x3C033F40")
        self.assertEqual(rows[1]["old_word"], "0x00000000")
        self.assertTrue(rows[0]["executable"])
        self.assertEqual(rows[0]["timing"], 1)

    def test_unmapped_and_bss(self):
        original = fixture()
        rows = analyze_projection(original, [write(0x100020), write(0x200000)])
        self.assertEqual([r["status"] for r in rows], ["not_file_backed", "unmapped"])
        with self.assertRaises(ValueError):
            project_words(original, [write(0x100004), write(0x100020)])

    def test_alias_and_header(self):
        overlap = fixture([(1, 0x140, 0x100004, 0x100004, 8, 8, 5, 4)])
        alias = fixture([(1, 0x104, 0x200000, 0x200000, 8, 8, 5, 4)])
        header = fixture([(1, 0, 0x200000, 0x200000, 8, 8, 4, 4)])
        for data, address, status in (
                (overlap, 0x100004, "ambiguous"),
                (alias, 0x100004, "aliased_file_offset"),
                (header, 0x200000, "protected_header")):
            with self.subTest(status=status):
                self.assertEqual(analyze_projection(data, [write(address)])[0]["status"], status)
                with self.assertRaises(ValueError):
                    project_words(data, [write(address)])

    def test_malformed(self):
        for data in (b"", fixture()[:100], fixture()[:0x105]):
            with self.assertRaises(ValueError):
                analyze_projection(data, [write(0x100004)])
        for writes in ([], [write(0x100001)], [write(0x100004)] * 2,
                       [PatchWrite(1, 0x100004, 1, 1, 1)],
                       [PatchWrite(1, 0x100004, 1, 1, 2)]):
            with self.assertRaises(ValueError):
                project_words(fixture(), writes)

    def test_normalized_instruction_spans(self):
        original = fixture()
        writes = [PatchWrite(1, 0x100006, 0xC4B4AC60, 4)]
        normalized, masks = normalize_executable_writes(original, writes)
        self.assertEqual([w.address for w in normalized], [0x100004, 0x100008])
        self.assertEqual([w.value for w in normalized], [0xAC603F40, 0x0000C4B4])
        self.assertEqual([row["byte_mask"] for row in masks], ["0xFFFF0000", "0x0000FFFF"])
        projected, _ = project_words(original, normalized)
        expected = bytearray(original)
        expected[0x106:0x10a] = bytes.fromhex("60 ac b4 c4")
        self.assertEqual(projected, bytes(expected))
        normalized, masks = normalize_executable_writes(original, [
            PatchWrite(1, 0x100004, 0x10, 5, 1), PatchWrite(1, 0x100005, 0x42, 7, 1)])
        self.assertEqual(normalized[0].value, 0x3c034210)
        self.assertEqual(masks[0]["source_lines"], [5, 7])
        for invalid in ([], [PatchWrite(1, 0x10001f, 0, 1, 2)],
                        [PatchWrite(1, 0x100004, 0, 1, 1)] * 2,
                        [PatchWrite(1, 0x100004, 0, 1, 1), PatchWrite(0, 0x100005, 0, 2, 1)],
                        [PatchWrite(1, 0x100004, 256, 1, 1)],
                        [PatchWrite(1, 0x100020, 0, 1)]):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                normalize_executable_writes(original, invalid)
        nonexec = fixture([(1, 0x180, 0x200000, 0x200000, 16, 16, 6, 4)])
        with self.assertRaises(ValueError):
            normalize_executable_writes(nonexec, [PatchWrite(1, 0x200000, 0, 1)])

    def test_normalized_receipt_authentication(self):
        from compare_ps2_patch_ir import authenticate_projection
        from project_ps2_patches import projection_report
        from common.ps2_patches import parse_pnach
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            elf = root / "game.elf"
            data = fixture()
            elf.write_bytes(data)
            patch_data = b"[unaligned]\npatch=1,EE,20100006,extended,C4B4AC60\n"
            patches = root / "patches"
            patches.mkdir()
            (patches / f"{pcsx2_crc(data):08X}.pnach").write_bytes(patch_data)
            out = root / "projection"
            out.mkdir()
            report, projected = projection_report(data, parse_pnach(patch_data), ["unaligned"], normalize=True, project=True)
            (out / "patched.elf").write_bytes(projected)
            marker = out / "projection.json"
            marker.write_text(json.dumps(report), encoding="utf-8")
            self.assertEqual(authenticate_projection(elf, patches, out)[1], report)
            report["executable_spans"][0]["byte_mask"] = "0xFFFFFFFF"
            marker.write_text(json.dumps(report), encoding="utf-8")
            with self.assertRaises(ValueError):
                authenticate_projection(elf, patches, out)

    def test_cli(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / "disc"
            source.mkdir()
            elf = source / "game.elf"
            data = fixture()
            elf.write_bytes(data)
            patches = root / "patches"
            patches.mkdir()
            pnach = patches / f"{pcsx2_crc(data):08X}.pnach"
            patch_data = b"[wide]\npatch=1,EE,20100004,extended,3C033F10\n"
            pnach.write_bytes(patch_data)
            out = root / "result"
            command = [sys.executable, str(ROOT / "tools_r5900/project_ps2_patches.py"),
                       str(elf), "--patch-dir", str(patches), "--group", "wide"]
            audit = json.loads(subprocess.check_output(command))
            self.assertTrue(audit["projectable"])
            self.assertFalse(audit["projected"])
            self.assertFalse(out.exists())
            result = subprocess.run(command + ["--out", str(out)], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(out.exists())
            full = command + ["--out", str(out), "--static-projection"]
            report = json.loads(subprocess.check_output(full))
            self.assertTrue(report["projected"])
            self.assertFalse(report["runtime_timing_implemented"])
            self.assertEqual(report["original_elf"]["sha256"], hashlib.sha256(data).hexdigest())
            patched = (out / "patched.elf").read_bytes()
            self.assertEqual(report["projected_elf"]["sha256"], hashlib.sha256(patched).hexdigest())
            self.assertEqual(report, json.loads((out / "projection.json").read_text()))
            result = subprocess.run(full, capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual((out / "patched.elf").read_bytes(), patched)
            self.assertEqual(elf.read_bytes(), data)
            self.assertEqual(pnach.read_bytes(), patch_data)


if __name__ == "__main__":
    unittest.main()
