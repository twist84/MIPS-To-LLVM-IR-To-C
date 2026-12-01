"""Validate fast-memory mode admission and source evidence."""
import hashlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_fastmem_evidence import fastmem_environment, fastmem_evidence, static_fastmem_inventory


class FastmemEvidenceTest(unittest.TestCase):
    def test_policy(self):
        word = b"EE fastmem word: enabled (direct physical RAM only)\r\n"
        scalar = b"EE fastmem scalar: enabled (8/16/32/64-bit physical RAM)\n"
        quad = b"EE fastmem quad: enabled (128-bit physical RAM)\n"
        for arm, raw in (("baseline", b""), ("control", b""), ("word", word),
                         ("scalar", word + scalar), ("quad", quad)):
            self.assertEqual(fastmem_evidence(raw, arm)["enabled"]["word"],
                             arm in ("word", "scalar"))
        self.assertEqual(fastmem_environment("scalar")["PS2_EE_FASTMEM_WORD"], "0")
        for raw, arm in ((word, "baseline"), (scalar, "scalar"), (word + word, "word"),
                         (word + quad, "quad")):
            with self.assertRaises(ValueError):
                fastmem_evidence(raw, arm)

    def test_inventory(self):
        raw = b"fastmem_word_direct_1:\nfastmem_scalar_direct_2:\nfastmem_quad_direct_3:\n"
        receipt = {"modules": {"a.ll": hashlib.sha256(raw).hexdigest()}}
        memory = io.BytesIO()
        with zipfile.ZipFile(memory, "w") as archive:
            archive.writestr("ir/a.ll", raw)
        with tempfile.TemporaryDirectory() as directory, zipfile.ZipFile(memory) as archive:
            root = Path(directory)
            (root / "a.ll").write_bytes(raw)
            self.assertEqual(static_fastmem_inventory(archive, receipt, root)["static_direct_sites"],
                             {"word": 1, "scalar": 1, "quad": 1})
            (root / "a.ll").write_bytes(raw + b"changed")
            with self.assertRaises(ValueError):
                static_fastmem_inventory(archive, receipt, root)


if __name__ == "__main__":
    unittest.main()
