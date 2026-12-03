"""Native patch object eligibility, without requiring llvmlite."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from build_ps2_patch_objects import select_reusable


class ObjectTests(unittest.TestCase):
    def test_verified_hits_and_misses(self):
        with tempfile.TemporaryDirectory() as temp:
            objects = Path(temp).resolve()
            data = b"native object"
            digest = hashlib.sha256(data).hexdigest()
            original = {"a.ll": "a" * 64, "b.ll": "b" * 64, "c.ll": "c" * 64}
            rows = []
            for name, value in original.items():
                obj = Path(name).stem + ".o"
                (objects / obj).write_bytes(data)
                rows.append({"input": "../ir/" + name, "object": obj,
                             "ir_sha256": value, "sha256": digest,
                             "size_bytes": len(data), "defined_symbols": [name]})
            target = {"optimization_level": 5}
            manifest = {**target, "complete": True, "path_format": "manifest-relative-v1",
                        "objects": rows, "object_count": 3, "input_module_count": 3,
                        "object_bytes": 3 * len(data)}
            (objects / "c.o").write_bytes(b"tampered")
            candidate = {**original, "b.ll": "d" * 64, "new.ll": "e" * 64}
            hits, misses = select_reusable(manifest, original, candidate, objects, target)
            self.assertEqual(list(hits), ["a.ll"])
            self.assertEqual(misses, {"b.ll": "ir_changed", "c.ll": "object_invalid",
                                      "new.ll": "missing"})
            for invalid in ({**manifest, "optimization_level": 0},
                            {**manifest, "complete": False},
                            {**manifest, "objects": [rows[0], rows[0], rows[2]]},
                            {**manifest, "object_bytes": 0}):
                with self.assertRaises(ValueError):
                    select_reusable(invalid, original, candidate, objects, target)
            with self.assertRaises(ValueError):
                select_reusable(manifest, candidate, candidate, objects, target)


if __name__ == "__main__":
    unittest.main()
