"""Compare the native data-dispatch generator with the existing Python linker."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from link_native_objects import build_dispatch_data_source


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="native-link-plan-") as temp:
        root = Path(temp).resolve()
        ir = root / "ir"
        ir.mkdir()
        batch = root / "batch"
        batch.mkdir()
        compiler = root / ("clang++.exe" if sys.platform == "win32" else "c++")
        compiler.write_bytes(b"fixture driver")
        source = root / "source"
        for name in ("src/runtime/ee_memory.cpp", "src/runtime/ee_unaligned.cpp",
                     "src/runtime/ee_exceptions.cpp", "src/runtime/ee_vu0.cpp",
                     "src/ee/recompiled_functions.cpp", "src/ee/ee_dispatcher.cpp",
                     "src/runtime/ee_dispatch_data_glue.cpp"):
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
        functions = []
        rows = []
        for name, addr, blocks in (("first", 0x1000, [0x1000, 0x1004]),
                                   ("second", 0x2000, [0x2000, 0x1004])):
            module = ir / (name + ".ll")
            module.write_bytes(name.encode())
            obj = batch / name / (name + ".o")
            obj.parent.mkdir()
            obj.write_bytes(name.encode() + b"object")
            functions.append({"name": name, "host_symbol": name, "vaddr": addr,
                              "block_pcs": blocks, "ir_path": module.name})
            rows.append({"name": name, "receipt": {"schema": "ps2-native-module-emission-v1",
                         "emitter": "llvm-cpp-sdk", "llvm_version": "22.1.8",
                         "target_triple": "fixture", "optimization_level": 0,
                         "object": obj.name, "ir_sha256": hashlib.sha256(module.read_bytes()).hexdigest(),
                         "sha256": hashlib.sha256(obj.read_bytes()).hexdigest(),
                         "size_bytes": obj.stat().st_size, "defined_symbols": [name],
                         "runtime_launch_allowed": False}})
        metadata = {"entry_point": 0x1000, "function_count": 2,
                    "functions_discovered": 4, "functions": functions}
        meta = ir / "ee_functions.json"
        meta.write_text(json.dumps(metadata))
        receipt = batch / "native-batch.json"
        receipt.write_text(json.dumps({"schema": "ps2-native-batch-v1", "complete": True,
                           "identity": {"profile": 0, "target": {"triple": "fixture", "llvm_version": "22.1.8"}},
                           "object_count": 2, "modules": rows[::-1], "runtime_launch_allowed": False}))
        output = root / "output.dll"
        def invoke(ok=True, digest=None):
            run = subprocess.run([str(cli), "link-plan", str(meta), str(batch),
                                  digest or hashlib.sha256(receipt.read_bytes()).hexdigest(),
                                  str(source), str(compiler), str(output)],
                                 capture_output=True, encoding="utf-8", errors="replace")
            assert run.returncode == (0 if ok else 1), run
            if ok:
                return json.loads(run.stdout)
            assert not run.stdout, run
        plan = invoke()
        assert plan["dispatch_source"] == build_dispatch_data_source(metadata, functions)
        assert [Path(p).stem for p in plan["objects"]] == ["first", "second"]
        assert len(plan["compile_commands"]) == 8 and not plan["runtime_launch_allowed"]
        assert not output.exists()
        invoke(False, "0" * 64)
        obj = batch / "second" / "second.o"
        old = obj.read_bytes()
        obj.write_bytes(b"corrupt")
        invoke(False)
        obj.write_bytes(old)
        functions[1]["block_pcs"] = [0x2000, 0x2000]
        meta.write_text(json.dumps(metadata))
        invoke(False)
        functions[1]["block_pcs"] = [0x2000, 0x1004]
        functions[1]["host_symbol"] = "bad;symbol"
        meta.write_text(json.dumps(metadata))
        invoke(False)
        assert not output.exists()
        # Large inventory exercises the bounded parallel digest path. Output
        # ordering and dispatch text remain identical to the serial reference.
        functions[1]["host_symbol"] = "second"
        for index in range(32):
            name = f"extra_{index}"
            addr = 0x3000 + 4 * index
            module = ir / (name + ".ll")
            module.write_bytes(name.encode())
            obj = batch / name / (name + ".o")
            obj.parent.mkdir()
            obj.write_bytes(name.encode() + b"object")
            functions.append({"name": name, "host_symbol": name, "vaddr": addr,
                              "block_pcs": [addr], "ir_path": module.name})
            row = dict(rows[0]["receipt"], object=obj.name,
                       ir_sha256=hashlib.sha256(module.read_bytes()).hexdigest(),
                       sha256=hashlib.sha256(obj.read_bytes()).hexdigest(),
                       size_bytes=obj.stat().st_size, defined_symbols=[name])
            rows.append({"name": name, "receipt": row})
        metadata["function_count"] = len(functions)
        meta.write_text(json.dumps(metadata))
        document = json.loads(receipt.read_text())
        document["object_count"] = len(rows)
        document["modules"] = rows[::-1]
        receipt.write_text(json.dumps(document))
        parallel = invoke()
        assert parallel["dispatch_source"] == build_dispatch_data_source(metadata, functions)
        assert [Path(p).stem for p in parallel["objects"]] == [fn["host_symbol"] for fn in functions]
        for path in (module, obj):
            old = path.read_bytes()
            path.write_bytes(bytes([old[0] ^ 1]) + old[1:])
            invoke(False)
            path.write_bytes(old)
        old = obj.read_bytes()
        obj.unlink()
        invoke(False)
        obj.write_bytes(old)
        assert invoke() == parallel
    print("native data-dispatch/link planning passed")


if __name__ == "__main__":
    main()
