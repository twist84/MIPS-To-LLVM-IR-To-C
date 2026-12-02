"""Exercise the actual IOP build script and load its produced libraries."""
import ctypes
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

BUILD, CONVERTER, CLANG = sys.argv[1:]
WINDOWS = sys.platform == "win32"
SUFFIX = ".dll" if WINDOWS else ".so"

SCRIPT = Path(__file__).resolve().parents[1] / "tools_r5900" / "build_iop_aot.py"

def run(*args):
    subprocess.run(args, check=True)

class Module(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char_p), ("base", ctypes.c_uint32),
                ("size", ctypes.c_uint32), ("hash", ctypes.c_uint64),
                ("entry", ctypes.c_void_p)]

class Context(ctypes.Structure):
    _fields_ = [(name, ctypes.c_void_p) for name in
                ("gpr", "hi", "lo", "ram", "cpu", "read", "write")] + [
                    (name, ctypes.c_uint32) for name in
                    ("budget", "executed", "pc", "next_pc", "in_delay", "branch_pc")]

def inspect(path, digest):
    lib = ctypes.CDLL(str(path))
    try:
        lib.iop_aot_module_count.restype = ctypes.c_uint32
        lib.iop_aot_modules.restype = ctypes.POINTER(Module)
        assert lib.iop_aot_module_count() == 1
        m = lib.iop_aot_modules()[0]
        assert (m.name, m.base, m.size, m.hash) == (b"fixture", 0x10000, 12, digest)
        assert m.entry
        gpr = (ctypes.c_uint32 * 32)()
        hi, lo = ctypes.c_uint32(), ctypes.c_uint32()
        gpr[31] = 0x30000
        c = Context(ctypes.addressof(gpr), ctypes.addressof(hi), ctypes.addressof(lo),
                    None, None, None, None, 32)
        entry = ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.POINTER(Context), ctypes.c_uint32)(m.entry)
        assert entry(ctypes.byref(c), m.base) == 0
        result = (tuple(gpr), c.executed, c.pc, c.next_pc, c.in_delay, c.branch_pc)
        assert gpr[8] == 42 and c.executed == 3 and c.pc == 0x30000, result
        return result
    finally:
        if WINDOWS:
            # The DLL must be unloaded before the temporary directory is removed.
            import _ctypes
            _ctypes.FreeLibrary(lib._handle)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    capture = root / "capture"
    capture.mkdir()
    data = struct.pack("<III", 0x2408002a, 0x03e00008, 0)
    digest = 14695981039346656037
    for byte in data:
        digest = ((digest ^ byte) * 1099511628211) & 0xffffffffffffffff
    (capture / "fixture.bin").write_bytes(data)
    (capture / "fixture.json").write_text(json.dumps({
        "name": "fixture", "base": 0x10000, "hash": f"{digest:016x}",
        "text_size": len(data), "exports": [0x10000]
    }))
    original = {p.name: hashlib.sha256(p.read_bytes()).digest() for p in capture.iterdir()}
    common = [sys.executable, str(SCRIPT), "--build-dir", BUILD, "--capture", str(capture),
              "--clang", CLANG, "--opt", "0", "--jobs", "2"]
    native, generated = root / "native", root / "generated"
    run(*common, "--out", str(native))
    run(*common, "--out", str(generated), "--llvm-to-c", CONVERTER)
    assert inspect(native / ("modules/fixture" + SUFFIX), digest) == inspect(generated / ("modules/fixture" + SUFFIX), digest)
    assert {p.name for p in (generated / "c").iterdir()} == {"fixture.c", "fixture.table.c"}
    assert {p.name: p.read_bytes() for p in (native / "ir").iterdir()} == {
        p.name: p.read_bytes() for p in (generated / "ir").iterdir()}
    assert not (native / "c").exists()
    assert original == {p.name: hashlib.sha256(p.read_bytes()).digest() for p in capture.iterdir()}
    before = (generated / ("modules/fixture" + SUFFIX)).read_bytes()
    rejected = subprocess.run([*common, "--out", str(generated), "--llvm-to-c", CONVERTER],
                              capture_output=True, text=True)
    assert rejected.returncode != 0 and "requires a fresh output directory" in rejected.stderr
    assert (generated / ("modules/fixture" + SUFFIX)).read_bytes() == before
    print("Expected rejection: existing output preserved")
    failed = root / "failed"
    rejected = subprocess.run([*common, "--out", str(failed), "--llvm-to-c", sys.executable if WINDOWS else "/bin/false"],
                              capture_output=True, text=True)
    assert rejected.returncode != 0 and not failed.exists()
    assert "C conversion failed" in rejected.stderr and "Traceback" not in rejected.stderr
    print("Expected rejection: failed converter published no output")
    print("IOP AOT production tool integration: PASS")
