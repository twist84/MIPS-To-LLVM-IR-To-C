"""Offline inventory regression; no game or production cache required."""
import copy
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
import prepare_ee_ir_pgo as pgo


def write(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(value if isinstance(value, bytes) else json.dumps(value).encode())
    return pgo.sha256(path)


class InventoryTest(unittest.TestCase):
    def test_orc_inputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            folder = root / "hot-expand" / "jit-1"
            record = {"entry": 4, "words": [[4, 0]], "ir_sha256": write(folder / "module.ll", b"module")}
            plan = write(folder / "plan.txt", b"EE_JIT_V1\n4 1 1\nee_fn_00000004\n4 0\n4\n")
            write(folder / "accepted.txt", b"4\n")
            receipt = {"elf_sha256": "elf", "expanded_functions": 1,
                       "ordinary_discovery_journal": {"schema": "ee-jit-discovery-v1",
                           "identity": {"elf_sha256": "elf", "patch": "none"}, "entries": [record]},
                       "ordinary_discovery_admissions": [{"record": record, "sequence": 1,
                           "blocks": [4], "plan_sha256": plan}]}
            self.assertEqual(len(pgo.ordinary_orc_inputs(root, receipt)), 1)
            changed = copy.deepcopy(receipt)
            changed["ordinary_discovery_admissions"][0]["sequence"] = 2
            with self.assertRaisesRegex(ValueError, "sequence"):
                pgo.ordinary_orc_inputs(root, changed)
            write(folder / "accepted.txt", b"8\n")
            with self.assertRaisesRegex(ValueError, "acknowledgement"):
                pgo.ordinary_orc_inputs(root, receipt)
            write(folder / "module.ll", b"changed")
            with self.assertRaisesRegex(ValueError, "digest"):
                pgo.ordinary_orc_inputs(root, receipt)

    def test_aot_inputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            generation = root / "generation-2"
            metadata = root / "ir" / "ee_functions.json"
            library = generation / "link" / "game.dll"
            elf = root / "game.elf"
            library_hash = write(library, b"library")
            elf_hash = write(elf, b"elf")
            hashes = {"module.ll": write(metadata.parent / "module.ll", b"IR")}
            meta_hash = write(metadata, {"function_count": 1, "functions": [
                {"ir_path": "module.ll", "host_symbol": "ee_fn_00000008"}]})
            provenance = write(metadata.parent / ".shared-ir-provenance.json",
                               {"metadata_sha256": meta_hash, "ir_hashes": hashes})
            identity = {"emitter_sha256": "emitter", "target": {"triple": "target"}, "profile": 5}
            batch = write(generation / "batch" / "native-batch.json", {"schema": "ps2-native-batch-v1",
                "complete": True, "identity": identity, "object_count": 1, "modules": [{"name": "module",
                    "receipt": {"ir_sha256": hashes["module.ll"], "defined_symbols": ["ee_fn_00000008"],
                                "optimization_level": 5}}]})
            link = write(generation / "link" / "native-link.json", {"schema": "ps2-experimental-data-link-v2",
                "complete": True, "batch_sha256": batch, "metadata_sha256": meta_hash,
                "compiler_sha256": "compiler", "target": identity["target"],
                "library_sha256": library_hash, "function_count": 1})
            generation_hash = write(generation / "generation.json", {"schema": "ps2-native-source-generation-v1",
                "complete": True, **identity, "compiler_sha256": "compiler", "batch_sha256": batch,
                "link_sha256": link, "library": "link/game.dll", "library_sha256": library_hash,
                "inputs": {"metadata_sha256": meta_hash, "provenance_sha256": provenance, "ir_hashes": hashes}})
            receipt = {"elf_sha256": elf_hash, "runner_arguments": [str(elf)], "selection": {
                "library": str(library), "library_sha256": library_hash, "pointer": {
                    "schema": "ps2-native-active-v1", "generation": generation.name, "profile": 5,
                    "generation_sha256": generation_hash, "metadata": str(metadata)}}}
            rows, _ = pgo.aot_inputs(receipt)
            self.assertEqual(rows[0]["ir_sha256"], hashes["module.ll"])
            write(metadata.parent / "module.ll", b"different")
            with self.assertRaisesRegex(ValueError, "digest"):
                pgo.aot_inputs(receipt)


if __name__ == "__main__":
    unittest.main()
