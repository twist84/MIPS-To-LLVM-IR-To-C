"""Link native guest objects with the actual R5900 data-dispatch runtime."""
import ctypes
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    cli = Path(sys.argv[1]).resolve()
    # Keep the clang++ spelling: resolving the symlink to clang loses C++ mode.
    compiler = Path(sys.argv[2]).absolute()
    source = Path(sys.argv[3]).resolve()
    with tempfile.TemporaryDirectory(prefix="native-link-") as temp:
        root = Path(temp).resolve()
        ir = root / "ir with spaces"
        ir.mkdir()
        metadata = ir / "ee_functions.json"
        functions = []
        for name, value, pc in (("guest_a", 17, 0x1000), ("guest_b", 29, 0x2000)):
            path = ir / (name + ".ll")
            path.write_text(f"define i32 @{name}(ptr %cpu, ptr %runtime) {{ ret i32 {value} }}\n")
            functions.append({"host_symbol": name, "ir_path": path.name,
                              "vaddr": pc, "block_pcs": [pc, pc + 4]})
        metadata.write_text(json.dumps({"functions": functions, "entry_point": 0x1000,
                                        "function_count": len(functions)}))
        manifest = ir / "inputs.json"
        manifest.write_text(json.dumps([fn["ir_path"] for fn in functions]))
        batch = root / "batch with spaces"
        subprocess.run([str(cli), "emit-batch", str(manifest), str(batch), "2", "2"], check=True)
        receipt_hash = digest(batch / "native-batch.json")
        dest = root / "link with spaces"
        args = [str(cli), "link-batch", str(metadata), str(batch), receipt_hash, str(source), str(compiler)]
        result = subprocess.run([*args, str(dest)], capture_output=True, encoding="utf-8", errors="replace")
        assert result.returncode == 0, (result.stdout, result.stderr)
        receipt = json.loads(result.stdout)
        assert receipt == json.loads((dest / "native-link.json").read_text())
        library = dest / receipt["library"]
        assert receipt["library_sha256"] == digest(library)
        assert receipt["function_count"] == 2 and not receipt["runtime_launch_allowed"]
        # Test real runtime export signatures and ownership lookups in a
        # separate process, so Windows can remove the DLL afterwards.
        code = """
import ctypes, sys
lib = ctypes.CDLL(sys.argv[1])
run = lib.ee_game_run
resolve = lib.ee_game_resolve_entry
resolve.argtypes = [ctypes.c_uint32]
resolve.restype = ctypes.c_void_p
owner = lib.ee_game_resolve_owner
owner.argtypes = [ctypes.c_uint32, ctypes.c_void_p]
owner.restype = ctypes.c_uint32
entry = ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p)
for pc, value in ((0x1000, 17), (0x2000, 29)):
    addr = resolve(pc)
    assert addr and owner(pc, addr) == pc
    assert resolve(pc + 4) == addr
    assert entry(addr)(None, None) == value
assert not resolve(0x12345678)
"""
        subprocess.run([sys.executable, "-c", code, str(library)], check=True)
        refused = subprocess.run([*args, str(dest)], capture_output=True)
        assert refused.returncode != 0 and digest(library) == receipt["library_sha256"]
        obj = batch / "guest_a" / "guest_a.o"
        obj.write_bytes(b"bad")
        bad = root / "corrupted"
        refused = subprocess.run([*args, str(bad)], capture_output=True)
        assert refused.returncode != 0 and not bad.exists()
    print("real R5900 data-dispatch link and export/owner ABI passed")


if __name__ == "__main__":
    main()
