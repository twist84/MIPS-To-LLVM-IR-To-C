#!/usr/bin/env python3
"""Exercise the SDK wrapper with real CTest, without compiling any sources."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from run_native_object_fixtures import REQUIRED


class NativeObjectFixtureTest(unittest.TestCase):
    def test_wrapper(self):
        wrapper = Path(__file__).with_name("run_native_object_fixtures.py")
        link = "ps2_backend_native_link"
        marker = "Native object fixture executed passes: 3/3"
        with tempfile.TemporaryDirectory(prefix="native-object-ctest-") as directory:
            build = Path(directory)
            inventory = build / "CTestTestfile.cmake"
            report = build / "native-object-fixtures.xml"

            def run(mode):
                lines = []
                for name in sorted(REQUIRED):
                    if name == link and mode == "missing":
                        continue
                    command = "false" if name == link and mode in ("skipped", "failed") else "true"
                    lines.append(f'add_test({name} "cmake" "-E" "{command}")')
                    if name == link and mode == "skipped":
                        lines.append(f"set_tests_properties({name} PROPERTIES SKIP_RETURN_CODE 1)")
                    if name == link and mode == "disabled":
                        lines.append(f"set_tests_properties({name} PROPERTIES DISABLED TRUE)")
                inventory.write_text("\n".join(lines) + "\n", encoding="utf-8")
                return subprocess.run([sys.executable, str(wrapper), str(build)],
                                      capture_output=True, text=True)

            for mode, diagnostic in (("missing", "expected one JUnit result, found 0"),
                                     ("skipped", "not an executed pass"),
                                     ("disabled", "not an executed pass"),
                                     ("failed", "CalledProcessError")):
                with self.subTest(mode=mode):
                    passed = run("pass")
                    self.assertEqual(passed.returncode, 0, passed)
                    self.assertIn(marker, passed.stdout)
                    previous = report.read_bytes()
                    rejected = run(mode)
                    self.assertNotEqual(rejected.returncode, 0, rejected)
                    self.assertNotIn(marker, rejected.stdout)
                    self.assertIn(diagnostic, rejected.stderr)
                    self.assertNotEqual(report.read_bytes(), previous)
            passed = run("pass")
            self.assertEqual(passed.returncode, 0, passed)
            self.assertIn(marker, passed.stdout)


if __name__ == "__main__":
    unittest.main()
