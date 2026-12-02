"""Exercise ordered gameplay seeding without retail assets or a recompiler."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from seed_ps2_patch_gameplay import extend_inventory


class SeedTests(unittest.TestCase):
    def test_ordered_batches_and_retry(self):
        def function(pc):
            return {"vaddr": hex(pc), "block_pcs": [hex(pc)]}

        entries = list(range(0x1000, 0x1000 + 260 * 4, 4))
        production = {"functions": [function(pc) for pc in entries]}
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            marker = work / "ee_functions.json"
            marker.write_text(json.dumps({"functions": [function(entries[0])]}))
            calls = []

            def append(recomp, elf, work, metadata, targets, *, reserved_entries=()):
                calls.append((list(targets), list(reserved_entries)))
                data = json.loads(metadata.read_text())
                # Simulate a skipped speculative sibling in the first batch.
                accepted = targets[:-1] if len(calls) == 1 else targets
                data["functions"].extend(function(pc) for pc in accepted)
                metadata.write_text(json.dumps(data))

            self.assertEqual(extend_inventory(None, None, work, marker, production,
                                              append=append), entries[1:])
            self.assertEqual([len(batch) for batch, _ in calls], [128, 128, 3, 1])
            self.assertEqual(calls[0][1], entries[1:])
            self.assertEqual(calls[-1][0], [entries[128]])
            self.assertEqual(len(json.loads(marker.read_text())["functions"]), 260)


if __name__ == "__main__":
    unittest.main()
