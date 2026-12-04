import unittest

from vu1_flag_liveness import dead_writes, transform


class FlagLivenessTests(unittest.TestCase):
    def test_overwritten_and_terminal_writes(self):
        events = {"entry": [(i, "push") for i in range(12)] + [(12, "read"), (13, "push")]}
        self.assertEqual(dead_writes(events, {"entry": []}, events), {0, 1, 2, 3, 13})

    def test_short_branch_keeps_history(self):
        events = {"entry": [(0, "push")], "long": [(i, "push") for i in range(1, 9)],
                  "short": [], "read": [(9, "read")]}
        edges = {"entry": ["long", "short"], "long": ["read"], "short": ["read"], "read": []}
        self.assertEqual(dead_writes(events, edges, events), set())
        edges["entry"] = ["long"]
        self.assertEqual(dead_writes(events, edges, events), {0})

    def test_loop_converges_and_exit_is_live(self):
        events = {"entry": [(0, "push")], "loop": [(1, "push")],
                  "read": [(2, "read")], "dead": [(3, "push")]}
        edges = {"entry": ["loop"], "loop": ["loop", "read"], "read": ["dead"], "dead": ["dead"]}
        self.assertEqual(dead_writes(events, edges, events), {3})

    def test_unknown_helper_fails_closed(self):
        with self.assertRaisesRegex(ValueError, "helper semantics"):
            transform("define internal void @vu_flag_push() { ret void }")


if __name__ == "__main__":
    unittest.main()
