#!/usr/bin/env python3
"""Regression for original-autotest comparison and failure attribution."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools_r5900"))
from compare_ps2autotests import compare
from ci.summarize_c23_autotests import combine, COUNT_KEYS
from run_ps2autotests import blob_hash, failure_stage


class ComparisonTests(unittest.TestCase):
    def test_backend_receipts(self):
        expected = b"-- TEST BEGIN\nvalue\n-- TEST END\n"
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            for backend in ("native", "c23"):
                run = root / backend / "runs" / "one"
                case = run / "cpu/ee/alu"
                case.mkdir(parents=True)
                (case / "expected.out").write_bytes(expected)
                (case / "test.out").write_bytes(expected)
                row = {"name": "cpu/ee/alu", "status": "PASS", "elf_blob": "elf",
                       "expected_blob": blob_hash(expected), "reference_revision": "ref",
                       "c23_backend_started": backend == "c23"}
                receipt = {"backend": backend, "runtime_revision": "runtime",
                           "native_tool_sha256": {}, "reference_revision": "ref",
                           "suite_total": 55, "selected": 1, "results": [row],
                           "backend_identity": {"optimization_level": 0}}
                (run / "summary.json").write_text(json.dumps(receipt), encoding="utf-8")
            result = compare(root / "native", root / "c23", 1)
            self.assertEqual(set(result["counts"].values()), {1})
            case = root / "c23/runs/one/cpu/ee/alu"
            (case / "test.out").write_bytes(expected.replace(b"value", b"other"))
            result = compare(root / "native", root / "c23", 1)
            self.assertEqual(result["counts"], {"native_expected": 1,
                                               "c23_expected": 0, "backend_equal": 0})
            self.assertIsNotNone(result["results"][0]["first_different_byte"])
            (case / "expected.out").write_bytes(b"changed")
            with self.assertRaises(ValueError):
                compare(root / "native", root / "c23", 1)

    def test_shard_aggregation(self):
        def report(name, passed=True):
            row = {"name": name, **dict.fromkeys(COUNT_KEYS, passed)}
            return {"identity": {"runtime_revision": "runtime"},
                    "selected": 1, "counts": dict.fromkeys(COUNT_KEYS, int(passed)),
                    "results": [row]}

        a, b = report("a"), report("b")
        result = combine([b, a], ["a", "b"])
        self.assertEqual([row["name"] for row in result["results"]], ["a", "b"])
        self.assertEqual(set(result["counts"].values()), {2})
        self.assertEqual(set(combine([a, report("b", False)], ["a", "b"])["counts"].values()), {1})
        with self.assertRaisesRegex(ValueError, "inconsistent shard identity"):
            combine([a, dict(b, identity={"runtime_revision": "other"})], ["a", "b"])
        with self.assertRaisesRegex(ValueError, "duplicate"):
            combine([a, a], ["a", "b"])
        with self.assertRaisesRegex(ValueError, "inventory mismatch"):
            combine([a], ["a", "b"])
        with self.assertRaisesRegex(ValueError, "inconsistent shard count"):
            combine([dict(a, counts=dict.fromkeys(COUNT_KEYS, 0)), b], ["a", "b"])

    def test_foundation_matrix_covers_all_original_tests(self):
        import re
        from run_ps2autotests import MANIFEST, select_tests
        manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
        workflow = (Path(__file__).resolve().parents[1] /
                    ".github/workflows/ci_llvm_to_c.yml").read_text(encoding="utf-8")
        for job, end in (("  test:\n", "  windows-build:\n"),
                         ("  windows-test:\n", "  windows:\n")):
            section = workflow.split(job, 1)[1].split(end, 1)[0]
            groups = re.findall(r"patterns: '([^']+)'\n\s+expect: (\d+)", section)
            actual = []
            for patterns, count in groups:
                selected = select_tests(manifest["tests"], patterns.split())
                self.assertEqual(len(selected), int(count), patterns)
                actual.extend(case["name"] for case in selected)
            self.assertEqual(len(actual), 55)
            self.assertEqual(len(set(actual)), 55)
            self.assertEqual(set(actual), {case["name"] for case in manifest["tests"]})

    def test_windows_extended_path_aliases(self):
        from r5900_layout import ordinary_windows_path
        drive = r"D:\a\repo\cold\case"
        self.assertEqual(ordinary_windows_path("\\\\?\\" + drive), drive)
        self.assertEqual(ordinary_windows_path(drive), drive)
        self.assertEqual(ordinary_windows_path(r"\\?\UNC\server\share\case"),
                         r"\\server\share\case")
        for special in (r"\\?\Volume{abc}\case", r"\\?\D:\case.",
                        r"\\?\D:\NUL", "\\\\?\\D:\\" + "a" * 260):
            self.assertEqual(ordinary_windows_path(special), special)

    def test_cold_ir_lock_stabilizes_parent_before_resolution(self):
        from unittest.mock import patch
        import shared_ee_ir as shared

        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary) / "cold" / "nested" / "case"
            original = shared.ir_directory
            calls = []

            def resolve(path):
                self.assertTrue(path.parent.is_dir())
                calls.append(path)
                return original(path)

            with patch.object(shared, "ir_directory", side_effect=resolve):
                with shared.ir_lock(work):
                    self.assertFalse(work.exists())
                    self.assertTrue(work.with_name(work.name + ".ee-ir.lock").is_file())
            self.assertEqual(len(calls), 2)
            self.assertEqual(calls[0], calls[1])

            # A real redirection during lock acquisition must still fail.
            other = work.parent / "other" / "ir"
            with patch.object(shared, "ir_directory",
                              side_effect=[work.resolve() / "ir", other]):
                with self.assertRaisesRegex(ValueError, "location changed"):
                    with shared.ir_lock(work):
                        self.fail("IR location change was accepted")
            with shared.ir_lock(work):
                pass

    def test_failure_stage(self):
        self.assertEqual(failure_stage(b"C23 failure stage: translation\n", "PASS",
                                       True, True), "translation")
        self.assertEqual(failure_stage(b"", "DIFF", True, True), "transcript")
        self.assertEqual(failure_stage(b"", "NO_OUTPUT", True, True), "execution")
        self.assertIsNone(failure_stage(b"", "PASS", True, True))


if __name__ == "__main__":
    unittest.main()
