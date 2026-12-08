#!/usr/bin/env python3
"""Exercise the real C6 JUnit acceptance parser using disposable reports."""
import tempfile
import unittest
from pathlib import Path
from c6_ctest_evidence import REQUIRED, require_executed, require_inventory


class C6EvidenceTest(unittest.TestCase):
    def test_inventory(self):
        self.assertEqual(len(REQUIRED), 23)
        require_inventory(REQUIRED)
        with self.assertRaises(ValueError):
            require_inventory(REQUIRED - {"vu0_runtime"})

    def test_native_object_results(self):
        required = {"ps2_backend_native_emit", "ps2_backend_native_batch",
                    "ps2_backend_native_link"}
        with tempfile.TemporaryDirectory() as directory:
            report = Path(directory) / "native.xml"
            def write_cases(names):
                report.write_text("<testsuite>" + "".join(
                    f'<testcase name="{name}" status="run"/>' for name in sorted(names)
                ) + "</testsuite>", encoding="utf-8")
            write_cases(required - {"ps2_backend_native_link"})
            with self.assertRaisesRegex(ValueError, "ps2_backend_native_link"):
                require_executed(report, required, required_tests=required)
            write_cases(required)
            self.assertEqual(require_executed(report, required, required_tests=required), 3)

    def test_results(self):
        with tempfile.TemporaryDirectory() as directory:
            report = Path(directory) / "results.xml"
            passed = '<testcase name="vu0_runtime" status="run"/>'
            for case in (
                '<testcase name="vu0_runtime" status="notrun"><skipped/></testcase>',
                '<testcase name="vu0_runtime" status="disabled"/>',
                '<testcase name="vu0_runtime" status="run"><failure/></testcase>',
                '<testcase name="vu0_runtime" status="run"><error/></testcase>',
                '<testcase name="vu0_runtime"/>',
                passed + passed,
                '<testcase name="unrelated" status="run"/>',
                "",
            ):
                with self.subTest(case=case):
                    report.write_text(f"<testsuite>{case}</testsuite>", encoding="utf-8")
                    with self.assertRaises(ValueError):
                        require_executed(report, ["vu0_runtime"])
            report.write_text(
                f'<testsuite>{passed}<testcase name="unrelated" status="notrun"><skipped/></testcase></testsuite>',
                encoding="utf-8",
            )
            self.assertEqual(require_executed(report, ["vu0_runtime", "unrelated"]), 1)
            self.assertEqual(require_executed(report, ["unrelated"]), 0)
            report.unlink()
            with self.assertRaises(FileNotFoundError):
                require_executed(report, ["vu0_runtime"])


if __name__ == "__main__":
    unittest.main()
