#!/usr/bin/env python3
"""Regression checks for the portable VUR1 reader and static export rewrite."""
import struct
import unittest

from vu1_isolated_replay import ABI, MAGIC, MEMORY, STATE, dynamic_ir, record_metadata


class Vu1IsolatedReplayTests(unittest.TestCase):
    def make_record(self):
        header = struct.pack("<6I2Q", MAGIC, 1, ABI, 0x730, 3, 4, 0x80e18246ed4922d9, 1)
        return (header + bytes(MEMORY + STATE + MEMORY) + struct.pack("<I", 1) + b"a" +
                bytes(STATE + MEMORY) + struct.pack("<I", 2) + b"ab" +
                struct.pack("<2I", 1, 5) + struct.pack("<10IQ", 0x730, 0, 0, 3, 4, 0, 0, 0, 0, 0, 0) +
                struct.pack("<I", 1))

    def test_record_identity_lengths_and_outcome(self):
        record = self.make_record()
        result = record_metadata(record)
        self.assertEqual((result["index"], result["pairs"], result["kicks"]), (52, 3, 1))
        self.assertTrue(result["accepted"])
        self.assertEqual(result["after_path_bytes"], 2)
        for bad in (record[:-1], record + b"x", b"BAD!" + record[4:],
                    record[:12] + struct.pack("<I", 0x738) + record[16:]):
            with self.assertRaises(ValueError):
                record_metadata(bad)

    def test_dynamic_exports(self):
        source = ("define dso_local hidden ptr @ee_vu1_aot_info_52() { ret ptr null }\n"
                  "define dso_local hidden ptr @ee_vu1_aot_code_52() { ret ptr null }\n"
                  "define dso_local hidden i32 @ee_vu1_program_52() { ret i32 0 }\n")
        win = dynamic_ir(source, 52, "accurate", True)
        self.assertIn("define dso_local dllexport i32 @ee_vu1_program(", win)
        self.assertNotIn("_52(", win)
        linux = dynamic_ir(source, 52, "accurate", False)
        self.assertIn("define dso_local ptr @ee_vu1_aot_info(", linux)
        with self.assertRaises(ValueError):
            dynamic_ir(source, 49, "accurate", False)


if __name__ == "__main__":
    unittest.main()
