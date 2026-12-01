"""Regression tests for stable guest link ordering and COFF map admission."""
from pathlib import Path
import sys
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_hot_layout import prioritize_guest_objects, map_addresses, layout_metrics


class HotLayoutTest(unittest.TestCase):
    def test_permutation(self):
        functions = [{"ir_path": name} for name in ("ir/a.ll", r"ir\b.ll", "ir/c.ll", "ir/d.ll")]
        objects = ["A", "B", "C", "D"]
        self.assertEqual(prioritize_guest_objects(functions, objects, ["d.ll", "b.ll"]),
                         ["D", "B", "A", "C"])
        self.assertEqual(objects, ["A", "B", "C", "D"])
        for bad in ([], ["b.ll", "b.ll"], ["absent.ll"], "b.ll", [1]):
            with self.assertRaises(ValueError):
                prioritize_guest_objects(functions, objects, bad)

    def test_map(self):
        raw = ("  Address         Publics by Value              Rva+Base               Lib:Object\n"
               " 0001:00000000       cold                       0000000180001000     cold.obj\n"
               " 0001:00000010       hot                        0000000180001010     hot.obj\n")
        result = map_addresses(raw, {"hot", "cold"})
        self.assertEqual(layout_metrics(result)["entry_span_bytes"], 16)
        self.assertEqual(layout_metrics(result)["entry_pages_4k"], 1)
        with self.assertRaises(ValueError):
            map_addresses(raw, {"missing"})
        with self.assertRaises(ValueError):
            map_addresses(raw + raw, {"hot", "cold"})


if __name__ == "__main__":
    unittest.main()
