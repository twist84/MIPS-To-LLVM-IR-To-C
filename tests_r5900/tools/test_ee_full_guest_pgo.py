"""Profile coverage and matched cold-object reuse accounting."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_ir_pgo import exercised_guest_modules, profile_use_entries, validate_thinlto_records


class FullGuestPgoTest(unittest.TestCase):
    def test_counts(self):
        raw = (b"Counters:\r\n  guest_a:\r\n    Hash: 0x1\r\n"
               b"    Counters: 2\r\n    Block counts: [0, 7]\r\n"
               b"  helper:\r\n    Block counts: [100]\r\n"
               b"  guest_b:\r\n    Block counts: [0, 0]\r\n")
        symbols = {"a.ll": "guest_a", "b.ll": "guest_b"}
        self.assertEqual(exercised_guest_modules(raw, symbols), ["a.ll"])
        with self.assertRaises(ValueError):
            exercised_guest_modules(raw, dict(symbols, c="guest_c"))
        with self.assertRaises(ValueError):
            exercised_guest_modules(raw + b"  guest_a:\n    Block counts: [1]\n", symbols)
        with self.assertRaises(ValueError):
            exercised_guest_modules(raw.replace(b"[0, 7]", b"[bad]"), symbols)

    def test_thinlto_reuse_identity(self):
        records = {"a.ll": {"ir_sha256": "a"}}
        symbols = {"a.ll": ["guest_a"]}
        row = {"object": "a.ll.o", "experimental_ir_pgo": "thinlto",
               "ir_sha256": "a", "defined_symbols": ["guest_a"]}
        validate_thinlto_records(records, {"a.ll": row}, symbols)
        for change in ({"ir_sha256": "b"}, {"object": "../a.ll.o"},
                       {"experimental_ir_pgo": "use"}, {"defined_symbols": ["other"]}):
            with self.assertRaises(ValueError):
                validate_thinlto_records(records, {"a.ll": dict(row, **change)}, symbols)
        with self.assertRaises(ValueError):
            validate_thinlto_records(records, {}, symbols)

    def test_cold_reuse(self):
        original = {"a": {"object": "old-a.o"}, "b": {"object": "old-b.o"}}
        control = {"a": {"object": "new-a.o", "sha256": "a"},
                   "b": {"object": "new-b.o", "sha256": "b"}}
        replacement = {"a": {"object": "pgo-a.o", "sha256": "c"}}
        root = Path("control").resolve()
        self.assertEqual(profile_use_entries(original, control, replacement, root),
                         [replacement["a"], dict(control["b"], object=str(root / "new-b.o"))])
        with self.assertRaises(ValueError):
            profile_use_entries(original, {"a": control["a"]}, replacement, root)


if __name__ == "__main__":
    unittest.main()
