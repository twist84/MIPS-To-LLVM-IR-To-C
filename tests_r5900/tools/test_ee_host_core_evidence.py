"""Host core placement receipt regression tests."""
from pathlib import Path
import sys
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_host_core_evidence import host_core_evidence


class HostCoreEvidenceTest(unittest.TestCase):
    def test_modes(self):
        ticks = b"Host CPU time: ee_100ns=300 vu1_100ns=200 process_100ns=550\r\n"
        pinned = b"Host core placement: mode=shared-l3 ee=0x1 vu1=0x4 l3=0xf\r\n"
        unpinned = b"Host core placement: mode=unrestricted ee=0x0 vu1=0x0 l3=0x0\n"
        self.assertEqual(host_core_evidence(pinned + ticks, "shared-l3")["other_cpu_100ns_approx"], 50)
        self.assertEqual(host_core_evidence(unpinned + ticks, "unrestricted")["ee_cpu_100ns"], 300)
        for bad in (pinned.replace(b"vu1=0x4", b"vu1=0x1"),
                    pinned.replace(b"ee=0x1", b"ee=0x3"),
                    pinned.replace(b"l3=0xf", b"l3=0x3"), pinned + pinned, unpinned):
            with self.assertRaises(ValueError):
                host_core_evidence(bad + ticks, "shared-l3")
        with self.assertRaises(ValueError):
            host_core_evidence(pinned + ticks.replace(b"vu1_100ns=200", b"vu1_100ns=0"), "shared-l3")


if __name__ == "__main__":
    unittest.main()
