#!/usr/bin/env python3
"""Exercise all C6 CTest shards using a disposable fixture inventory."""
from collections import Counter
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

from c6_ctest_evidence import REQUIRED
from ctest_shard import SHARDS


class C6ShardTest(unittest.TestCase):
    def test_shards(self):
        runner = Path(__file__).with_name("ctest_shard.py")
        names = REQUIRED | {"extra_fast_fixture"}
        target = "game_runner_end_to_end_0"
        with tempfile.TemporaryDirectory(prefix="c6-shard-ctest-") as directory:
            build = Path(directory)
            inventory = build / "CTestTestfile.cmake"

            def configure(omit=None, disabled=None):
                lines = [f'add_test({name} "cmake" "-E" "true")'
                         for name in sorted(names, reverse=True) if name != omit]
                if disabled is not None:
                    lines.append(f"set_tests_properties({disabled} PROPERTIES DISABLED TRUE)")
                inventory.write_text("\n".join(lines) + "\n", encoding="utf-8")

            def invoke(shard, require_c6=True):
                args = [sys.executable, str(runner), "--build-dir", str(build),
                        "--shard", shard]
                if require_c6:
                    args.append("--require-c6")
                return subprocess.run(args, capture_output=True, text=True)

            def report(shard):
                return build / "Testing" / f"ctest-{shard}.xml"

            configure()
            observed = Counter()
            for shard in SHARDS:
                result = invoke(shard)
                self.assertEqual(result.returncode, 0, result)
                cases = list(ET.parse(report(shard)).getroot().iter("testcase"))
                self.assertTrue(cases)
                executed = [case.get("name") for case in cases]
                self.assertTrue(all(case.get("status") == "run" for case in cases))
                self.assertTrue(all(case.find(tag) is None for case in cases
                                    for tag in ("failure", "error", "skipped")))
                if shard.startswith("game-"):
                    self.assertEqual(executed, ["game_runner_end_to_end_" + shard[-1]])
                else:
                    self.assertTrue(all(not name.startswith("game_runner_end_to_end_")
                                        for name in executed))
                observed.update(executed)
                count = len(set(executed) & REQUIRED)
                self.assertIn(f"C6 executed passing fixtures: {count} ({shard})", result.stdout)
            self.assertEqual(observed, Counter({name: 1 for name in names}))
            self.assertEqual(len(REQUIRED), 23)

            # CTest with --no-tests=error can reject an entirely disabled
            # shard before the JUnit executed-pass check runs.
            configure(disabled=target)
            rejected = invoke("game-0")
            self.assertNotEqual(rejected.returncode, 0, rejected)
            self.assertTrue("not an executed pass" in rejected.stderr or
                            "No tests were found" in rejected.stderr, rejected)
            self.assertNotIn("C6 executed passing fixtures:", rejected.stdout)
            self.assertTrue(report("game-0").is_file())
            cases = list(ET.parse(report("game-0")).getroot().iter("testcase"))
            self.assertEqual([case.get("name") for case in cases], [target])
            self.assertEqual(cases[0].get("status"), "disabled")

            # A missing mandatory entry fails before CTest execution and
            # must remove the previous report in both invocation modes.
            for require_c6 in (True, False):
                configure()
                self.assertEqual(invoke("game-0", require_c6).returncode, 0)
                self.assertTrue(report("game-0").is_file())
                configure(omit=target)
                rejected = invoke("game-0", require_c6)
                self.assertNotEqual(rejected.returncode, 0, rejected)
                self.assertIn("Missing mandatory CTest tests:", rejected.stderr)
                self.assertFalse(report("game-0").exists())

            configure()
            self.assertEqual(invoke("game-0").returncode, 0)
            self.assertTrue(report("game-0").is_file())


if __name__ == "__main__":
    unittest.main()
