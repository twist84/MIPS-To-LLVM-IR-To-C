"""SDK extraction tests using a small synthetic XZ archive."""
import io
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900" / "ci"))
from extract_windows_llvm_sdk import REQUIRED, extract


class TestExtraction(unittest.TestCase):
    def make_archive(self, path, names):
        with tarfile.open(path, "w:xz") as archive:
            for name in names:
                member = tarfile.TarInfo(name)
                member.size = 3
                archive.addfile(member, io.BytesIO(b"SDK"))

    def test_sdk(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            archive = folder / "sdk.tar.xz"
            root = folder / "sdk"
            root.mkdir()
            self.make_archive(archive, ["llvm/" + name for name in REQUIRED])
            extract(archive, root, "receipt")
            self.assertEqual((root / "foundation-sdk-receipt.txt").read_text().strip(), "receipt")
            self.assertTrue(all((root / name).read_bytes() == b"SDK" for name in REQUIRED))
            with self.assertRaises(ValueError):
                extract(archive, root, "receipt")
            self.assertTrue(archive.is_file())

    def test_incomplete_or_escaping_archive(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            archive = folder / "sdk.tar.xz"
            root = folder / "sdk"
            root.mkdir()
            self.make_archive(archive, ["llvm/bin/clang.exe"])
            with self.assertRaises(ValueError):
                extract(archive, root, "receipt")
            self.assertFalse(any(root.iterdir()))
            self.make_archive(archive, ["../escape.txt"])
            with self.assertRaises(tarfile.FilterError):
                extract(archive, root, "receipt")
            self.assertFalse(any(root.iterdir()))
            self.assertFalse((folder / "escape.txt").exists())
            self.assertTrue(archive.is_file())


if __name__ == "__main__":
    unittest.main()
