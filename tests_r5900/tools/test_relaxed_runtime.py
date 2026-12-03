#!/usr/bin/env python3
"""Check experimental axes without proprietary inputs or a host GPU."""
from pathlib import Path
import hashlib
import json
import tempfile
from unittest.mock import patch
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from replay_relaxed_runtime import (compare, matrix, validate_retained_pair, runtime_pair,
                                    p5_matrix, iop_quantum_evidence)


class RelaxedMatrixTest(unittest.TestCase):
    def test_order_and_isolation(self):
        rows = list(matrix())
        self.assertEqual(len(rows), 20)
        for group in ("scheduler", "presentation", "locked"):
            arms = [[(name, window, speed, flags) for g, r, name, window, speed, flags in rows
                     if g == group and r == repeat] for repeat in (1, 2)]
            self.assertEqual(arms[0], list(reversed(arms[1])))
            self.assertEqual(arms[0][0][3], {})
        for group, _, name, window, speed, flags in rows:
            if group == "scheduler":
                self.assertFalse(window)
                self.assertEqual(speed, 0)
                self.assertNotIn("PS2_GS_PRESENT_INTERVAL", flags)
            if name == "backoff32":
                self.assertEqual(flags["PS2_VU1_BACKGROUND_POLL_BACKOFF"], "32")
                self.assertNotIn("PS2_VU1_BACKGROUND_POLL_STRIDE", flags)
                self.assertEqual(flags["PS2_VIF1_DETERMINISTIC_BATCH"], "0")
            if name == "adaptive":
                self.assertTrue(window)
                self.assertEqual(speed, 100)

    def test_retained_pair_is_bound_to_accepted_receipt(self):
        pub = runtime_pair.pub
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            original = b"original"
            projected = b"patched"
            projection = {
                "original_elf": {"sha256": hashlib.sha256(original).hexdigest()},
                "projected_elf": {"sha256": hashlib.sha256(projected).hexdigest()},
                "writes": [{"address": "0x00100000", "old_word": "0x12345678",
                            "new_word": "0x00000000", "timing": 1,
                            "executable": True, "status": "file_backed"}],
            }
            target = {"target_triple": "fixture"}
            link = {"sources": {"old.cpp": "old"}, "toolchain": {"id": "fixture"},
                    "linker": "same", "publisher": "same"}
            inputs = {"game": "game", "projection": projection, "target": target,
                      "opt": 0, "link": link, "preparer": "historical"}
            key = runtime_pair.digest_json(inputs)
            pair = root / ("runtime-pair-" + key[:24])
            pair.mkdir()
            for name in runtime_pair.FILES:
                path = pair / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes({"original.elf": original, "patched.elf": projected,
                                  runtime_pair.PLAN: runtime_pair.plan_bytes(projection)}
                                 .get(name, b"fixture"))
            receipt = pair / "runtime-pair.json"
            record = {"schema": runtime_pair.SCHEMA, "complete": True,
                      "runtime_launch_allowed": False, "key": key, "inputs": inputs,
                      "files": {name: pub.digest(pair, name) for name in runtime_pair.FILES}}
            receipt.write_text(json.dumps(record), encoding="utf-8")
            accepted = {"authentication": {"pair": key,
                         "pair_receipt_sha256": pub.digest(pair, receipt.name)}}
            current = dict(link, sources={"old.cpp": "new", "new.cpp": "new"})
            with patch.object(pub, "authenticate_projection", return_value=("game", projection)), \
                    patch.object(pub, "native_identity", return_value=target), \
                    patch.object(pub, "link_identity", return_value=current), \
                    patch.object(runtime_pair, "validate_link") as verify_link:
                self.assertEqual(validate_retained_pair(pair, root / "elf", root, accepted), record)
                self.assertEqual(verify_link.call_count, 2)
                # Ordinary validation must still reject the old source map.
                with self.assertRaises(ValueError):
                    runtime_pair.validate_pair(pair, root / "elf", root, runtime=True)
                with patch.object(pub, "link_identity", return_value=dict(current, linker="changed")):
                    with self.assertRaisesRegex(ValueError, "tooling or toolchain"):
                        validate_retained_pair(pair, root / "elf", root, accepted)
                (pair / "original.elf").write_bytes(b"tampered")
                with self.assertRaisesRegex(ValueError, "file or plan"):
                    validate_retained_pair(pair, root / "elf", root, accepted)
                (pair / "original.elf").write_bytes(original)
                receipt.write_text(json.dumps(record) + "\n", encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "receipt differs"):
                    validate_retained_pair(pair, root / "elf", root, accepted)

    def test_p5_matrix(self):
        rows = list(p5_matrix())
        self.assertEqual(len(rows), 8)
        first = [row[2:] for row in rows if row[1] == 1]
        second = [row[2:] for row in rows if row[1] == 2]
        self.assertEqual(first, list(reversed(second)))
        self.assertEqual([flags.get("PS2_IOP_IDLE_SERVICE_QUANTUM", "1")
                          for _, _, _, flags in first], ["1", "8", "32", "64"])
        self.assertTrue(all(window and speed == 0 and
                            flags["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"] == "0"
                            for _, window, speed, flags in first))
        log = ("IOP idle service quantum: 8\n"
               "IOP idle quantum totals: deferred=50 max_deferred_debt=7 terminal_debt=0\n")
        self.assertEqual(iop_quantum_evidence(log, 8)["deferred"], 50)
        with self.assertRaises(ValueError):
            iop_quantum_evidence(log.replace("terminal_debt=0", "terminal_debt=1"), 8)
        with self.assertRaises(ValueError):
            iop_quantum_evidence(log.replace("max_deferred_debt=7", "max_deferred_debt=8"), 8)

    def test_differences_are_evidence(self):
        control = {"trace": {"samples": 1}, "raw_sha256": "a",
                   "fields": 60, "instruction_attempts": 100, "activation": "x"}
        row = dict(control, raw_sha256="b", fields=59, instruction_attempts=98)
        result = compare(row, {"pc": 2}, control, {"pc": 1})
        self.assertFalse(result["guest_report_match"])
        self.assertFalse(result["raw_image_match"])
        self.assertTrue(result["trace_match"])
        self.assertEqual(result["fields_delta"], -1)


if __name__ == "__main__":
    unittest.main()
