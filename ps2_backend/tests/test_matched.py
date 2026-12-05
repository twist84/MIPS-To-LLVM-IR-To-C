"""Synthetic matched generation verification; no LLVM or retail assets."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
import patch_cache_store as reference


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0
    with tempfile.TemporaryDirectory(prefix="native-matched-") as temp:
        root = Path(temp).resolve()
        inputs = {"sample": None, "native": True, "opt": 0,
                  "é": {"😀": "line\n\t\u007f", "value": -1, "list": [True, False, 0]}}
        key = hashlib.sha256(json.dumps(inputs, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
        generation = root / "generated" / "patches" / "TEST" / ("matched-" + key[:24])
        receipt = {"schema": "ps2-matched-patch-ir-v1", "key": key, "inputs": inputs,
                   "complete": True, "runtime_executed": False, "arms": {},
                   "native": {"complete": True, "sample_unchanged": None,
                              "manifest_sha256": {}, "target": {"target_triple": "fixture", "optimization_level": 0}}}
        def write(path, value):
            path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        for arm in ("original", "projected"):
            folder = generation / arm
            ir = folder / "ir"
            objects = folder / "objects"
            ir.mkdir(parents=True)
            objects.mkdir()
            module = ir / "a.ll"
            module.write_bytes(arm.encode())
            hashes = {"a.ll": reference.digest(module)}
            meta = ir / "ee_functions.json"
            write(meta, {"function_count": 1, "functions": [{"ir_path": "a.ll"}]})
            receipt["arms"][arm] = {"ir_sha256": hashes, "modules": 1,
                                    "metadata_sha256": reference.digest(meta)}
            obj = objects / "a.o"
            obj.write_bytes(b"native")
            manifest = objects / "objects.json"
            write(manifest, {"complete": True, "backend": "llvm",
                  "path_format": "manifest-relative-v1", "object_count": 1, "input_module_count": 1,
                  "object_bytes": 6, **receipt["native"]["target"],
                  "objects": [{"input": "../ir/a.ll", "object": "a.o", "size_bytes": 6,
                               "sha256": reference.digest(obj), "ir_sha256": hashes["a.ll"]}]})
            receipt["native"]["manifest_sha256"][arm] = reference.digest(manifest)
        marker = generation / "matched-comparison.json"
        write(marker, receipt)
        expected = {"key": key, "ir_modules": 2, "object_modules": 2,
                    "object_bytes": 12, "native": True, "runtime_launch_allowed": False}
        def invoke(ok=True, result=expected):
            nonlocal count
            run = subprocess.run([str(cli), "verify-matched", str(generation)],
                                 capture_output=True, encoding="utf-8", errors="replace")
            assert run.returncode == (0 if ok else 1), run
            assert json.loads(run.stdout) == result if ok else not run.stdout, run
            count += 1
        assert len(list(reference.generation_inventories(generation))) == 4
        invoke()
        for name, value in (("key", "0" * 64), ("complete", False), ("runtime_executed", True)):
            write(marker, dict(receipt, **{name: value}))
            invoke(False)
        write(marker, dict(receipt, inputs=dict(inputs, opt=1)))
        invoke(False)
        for invalid in (1.0, 2**64, -2**63 - 1):
            altered = dict(inputs, opt=invalid)
            altered_key = hashlib.sha256(json.dumps(altered, sort_keys=True,
                separators=(",", ":")).encode()).hexdigest()
            write(marker, dict(receipt, inputs=altered, key=altered_key))
            # Rename to the recomputed key so the rejection exercises the
            # numeric identity restriction, not just a directory mismatch.
            renamed = generation.with_name("matched-" + altered_key[:24])
            generation.rename(renamed)
            try:
                run = subprocess.run([str(cli), "verify-matched", str(renamed)],
                                     capture_output=True, encoding="utf-8", errors="replace")
                assert run.returncode == 1 and not run.stdout, run
                assert "unsupported canonical receipt value" in run.stderr, run
                count += 1
            finally:
                renamed.rename(generation)
        write(marker, dict(receipt, native=dict(receipt["native"], sample_unchanged=1)))
        invoke(False)
        write(marker, dict(receipt, native=None))
        invoke(result=dict(expected, native=False, object_modules=0, object_bytes=0))
        write(marker, receipt)
        reference.compact_generation(generation, apply=True)
        invoke()
        blob = reference.View(generation / "original" / "objects").resolve("a.o")
        blob.write_bytes(b"changed")
        invoke(False)
        blob.write_bytes(b"native")
        invoke()
        # Authenticated bytes alone must not excuse a forged size or ownership.
        reference.materialize_generation(generation, apply=True)
        objects = generation / "original" / "objects" / "objects.json"
        original = objects.read_bytes()
        manifest = json.loads(original)
        manifest["objects"][0]["size_bytes"] = 7
        manifest["object_bytes"] = 7
        write(objects, manifest)
        receipt["native"]["manifest_sha256"]["original"] = reference.digest(objects)
        write(marker, receipt)
        invoke(False)
        objects.write_bytes(original)
        receipt["native"]["manifest_sha256"]["original"] = reference.digest(objects)
        write(marker, receipt)
        invoke()
    print(f"native matched generation: {count} cases passed")


if __name__ == "__main__":
    main()
