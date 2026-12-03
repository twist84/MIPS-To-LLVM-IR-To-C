"""Retained-pipeline admission gates (no compiler or retail assets required)."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
import replay_ps2_patch_pipeline as pipeline


class PipelineTests(unittest.TestCase):
    def test_exact_retained_libraries(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            stages = {}
            paths = []
            for arm in pipeline.ARMS:
                data = arm.encode()
                path = root / ("guest-pgo-" + arm) / "use" / "game-translated.dll"
                path.parent.mkdir(parents=True)
                path.write_bytes(data)
                paths.append(path)
                stages[arm] = {"builds": {"use": {"library_bytes": len(data),
                                                  "library_sha256": hashlib.sha256(data).hexdigest()}}}
            summary = {"guest_pgo": stages}
            self.assertEqual(pipeline.retained_libraries(root, summary), tuple(paths))
            paths[1].write_bytes(b"X" * len(b"projected"))
            with self.assertRaises(ValueError):
                pipeline.retained_libraries(root, summary)

    def test_unknown_archive_refused(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "unknown.zip"
            path.write_bytes(b"unknown")
            with self.assertRaises(ValueError):
                pipeline.read_guest_prior(path, {}, {}, {})


if __name__ == "__main__":
    unittest.main()
