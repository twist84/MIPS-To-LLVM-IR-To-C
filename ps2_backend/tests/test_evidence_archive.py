"""Check local ZIP packaging without a game, runtime or additional archive SDK."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

CMAKE = sys.argv.pop(1)
SCRIPT = Path(__file__).resolve().parents[2] / "scripts_r5900" / "archive_ps2_evidence.cmake"


class EvidenceArchiveTest(unittest.TestCase):
    def test_archive_and_refuse_overwrite(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            source = root / "run with spaces"
            source.mkdir()
            (source / "nested").mkdir()
            files = {
                "session.json": b'{"exit_code": 4}',
                "runner.log": b"sample\n" * 1000,
                "default.profraw": bytes(range(256)),
                "nested/evidence.bin": b"\x00\xff",
                "nested/.hidden": b"hidden",
            }
            for name, content in files.items():
                (source / name).write_bytes(content)
            command = [CMAKE, "-DEVIDENCE=" + str(source), "-P", str(SCRIPT)]
            result = subprocess.run(command, capture_output=True, text=True, check=True)
            output = source.with_suffix(".zip")
            self.assertIn("SHA-256:", result.stdout)
            with zipfile.ZipFile(output) as archive:
                self.assertIsNone(archive.testzip())
                self.assertEqual({n for n in archive.namelist() if not n.endswith("/")},
                                 {source.name + "/" + name for name in files})
                for name, content in files.items():
                    self.assertEqual(archive.read(source.name + "/" + name), content)
                    self.assertEqual((source / name).read_bytes(), content)
            original = output.read_bytes()
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            self.assertEqual(output.read_bytes(), original)
            self.assertEqual(list(root.glob("*.tmp")), [])

    def test_missing_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory).resolve() / "missing"
            result = subprocess.run([CMAKE, "-DEVIDENCE=" + str(source), "-P", str(SCRIPT)],
                                    capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(source.with_suffix(".zip").exists())


if __name__ == "__main__":
    unittest.main()
