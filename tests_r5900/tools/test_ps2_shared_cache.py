"""Exercise the sparse patch linker and real LLVM delta emission."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))

import patch_cache_store as store
import refresh_ps2_patch_ir as matched
import link_native_objects as linker
import run_game
from build_ps2_patch_objects import select_reusable


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


class SharedPatchTests(unittest.TestCase):
    def fixture(self, game, value, *, prior=None, sparse=True):
        inputs = {"projection": {"original_elf": {"sha256": "original"}, "groups": [str(value)]},
                  "recompiler": "recompiler", "sources": {"source": "hash"},
                  "coverage_metadata": "metadata", "coverage_receipt": "receipt",
                  "policy": {"cold": ["--jump-table-pilot"]}, "opt": 0,
                  "native_target": matched.native_identity(0),
                  "tooling": matched.tooling_identity(True), "native": True, "sample": None}
        if prior is not None:
            record = json.loads((prior / "matched-comparison.json").read_text(encoding="utf-8"))
            inputs["control"] = {"key": record["key"],
                                 "receipt_sha256": store.digest(prior / "matched-comparison.json")}
        key = matched.digest_json(inputs)
        generation = game / ("matched-" + key[:24])
        hashes, arms = {}, {}
        for arm, result in (("original", 1), ("projected", value)):
            ir = generation / arm / "ir"
            ir.mkdir(parents=True)
            sources = {"a.ll": "define i32 @ee_fn_00100000() { ret i32 7 }\n",
                       "b.ll": f"define i32 @ee_fn_00100004() {{ ret i32 {result} }}\n"}
            functions = []
            for i, (name, text) in enumerate(sources.items()):
                path = ir / name
                path.write_bytes(text.encode())
                pc = 0x100000 + 4 * i
                functions.append({"ir_path": name, "name": name,
                                  "host_symbol": f"ee_fn_{pc:08x}",
                                  "vaddr": pc, "block_pcs": [pc]})
            meta = ir / "ee_functions.json"
            write_json(meta, {"function_count": len(functions), "functions": functions,
                              "path_format": "manifest-relative-v1"})
            hashes[arm] = run_game.hash_ir_modules(ir, functions, require_owned_directory=True)
            arms[arm] = {"ir_sha256": hashes[arm], "modules": len(functions),
                         "metadata_sha256": store.digest(meta),
                         "coverage": {"missing_dispatch_entries": [], "missing_production_block_pcs": []}}
        native = matched.emit_native(generation, hashes, 0, 1, None, prior=prior,
                                     inputs=inputs, sparse=sparse)
        write_json(generation / "matched-comparison.json",
                   {"schema": "ps2-matched-patch-ir-v1", "complete": True, "runtime_executed": False,
                    "key": key, "inputs": inputs, "native": native, "arms": arms})
        return generation, hashes, native

    def link_inputs(self, generation, arm):
        return linker.load_inputs(generation / arm / "ir" / "ee_functions.json",
                                  generation / arm / "objects")

    def test_delta_emission_and_linker_resolution(self):
        with tempfile.TemporaryDirectory() as temp:
            game = Path(temp).resolve() / "generated" / "patches" / "TEST"
            generation, hashes, native = self.fixture(game, 2)
            self.assertEqual((native["reused"], native["emitted"]), (1, 1))
            for arm in ("original", "projected"):
                self.assertEqual(list((generation / arm / "objects").glob("*.o")), [])
            original = self.link_inputs(generation, "original")
            patched = self.link_inputs(generation, "projected")
            self.assertEqual(original[3][0], patched[3][0])
            self.assertNotEqual(original[3][1], patched[3][1])
            self.assertEqual(len(list((game / store.STORE / "objects").rglob("*.o"))), 3)
            self.assertEqual([r["host_symbol"] for r in original[2]],
                             [r["host_symbol"] for r in patched[2]])
            receipt = (generation / "matched-comparison.json").read_bytes()
            report = store.compact_generation(generation, apply=True)
            self.assertGreater(report["local_bytes"], report["new_blob_bytes"])
            self.assertEqual(len(list((game / store.STORE / "ir").rglob("*.ll"))), 3)
            self.assertEqual(receipt, (generation / "matched-comparison.json").read_bytes())
            for arm in ("original", "projected"):
                directory = generation / arm / "ir"
                self.assertEqual(list(directory.glob("*.ll")), [])
                meta = json.loads((directory / "ee_functions.json").read_text(encoding="utf-8"))
                self.assertEqual(run_game.hash_ir_modules(directory, meta["functions"],
                                 require_owned_directory=True), hashes[arm])
            self.assertEqual(store.compact_generation(generation, apply=True),
                             {"local_bytes": 0, "new_blob_bytes": 0})
            # A later generation reuses the sparse original without
            # re-emitting or materializing any of its two objects.
            other, _, native2 = self.fixture(game, 3, prior=generation)
            self.assertEqual((native2["control_reused"], native2["control_emitted"],
                              native2["reused"], native2["emitted"]), (2, 0, 1, 1))
            self.assertEqual(self.link_inputs(other, "original")[3], original[3])
            self.assertEqual(len(list((game / store.STORE / "objects").rglob("*.o"))), 4)

    def test_legacy_migration_round_trip_and_corruption(self):
        with tempfile.TemporaryDirectory() as temp:
            game = Path(temp).resolve() / "generated" / "patches" / "TEST"
            generation, _, _ = self.fixture(game, 2, sparse=False)
            original = self.link_inputs(generation, "original")
            patched = self.link_inputs(generation, "projected")
            local_before = {p.relative_to(generation): p.read_bytes()
                            for p in generation.rglob("*") if p.is_file()}
            preview = store.compact_generation(generation)
            self.assertFalse((game / store.STORE).exists())
            applied = store.compact_generation(generation, apply=True)
            self.assertEqual(preview, applied)
            self.assertGreater(applied["local_bytes"], applied["new_blob_bytes"])
            for arm, old in (("original", original), ("projected", patched)):
                now = self.link_inputs(generation, arm)
                self.assertEqual(old[:3], now[:3])
                self.assertEqual([local_before[p.relative_to(generation)] for p in old[3]],
                                 [p.read_bytes() for p in now[3]])
            path = self.link_inputs(generation, "projected")[3][0]
            raw = path.read_bytes()
            path.write_bytes(b"corruption")
            with self.assertRaises(ValueError):
                self.link_inputs(generation, "projected")
            with self.assertRaises(ValueError):
                store.materialize_generation(generation, apply=True)
            path.write_bytes(raw)
            index = generation / "original" / "objects" / store.INDEX
            original_index = index.read_bytes()
            data = json.loads(original_index)
            data["modules"]["a.o"] = "0" * 64
            write_json(index, data)
            with self.assertRaises(ValueError):
                self.link_inputs(generation, "original")
            index.write_bytes(original_index)
            store.materialize_generation(generation, apply=True)
            for name, data in local_before.items():
                self.assertEqual((generation / name).read_bytes(), data)
            self.assertFalse(any(generation.rglob(store.INDEX)))
            self.assertEqual(self.link_inputs(generation, "original")[3], original[3])

    def test_cleanup_preview_and_tracked_protection(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            subprocess.run(["git", "init", "-q", str(root)], check=True)
            game = root / "generated" / "patches" / "TEST"
            generation, _, _ = self.fixture(game, 2, sparse=False)
            command = [sys.executable, str(ROOT / "scripts" / "cleanup_project.py"),
                       "--root", str(root), "--game", "TEST", "--patch-only", "--compact-patches"]
            subprocess.run(command, check=True, capture_output=True)
            self.assertFalse((game / store.STORE).exists())
            marker = generation / "matched-comparison.json"
            subprocess.run(["git", "-C", str(root), "add", str(marker)], check=True)
            result = subprocess.run(command + ["--apply"], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse((game / store.STORE).exists())


if __name__ == "__main__":
    unittest.main()
