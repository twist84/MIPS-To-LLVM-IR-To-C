"""Run identical production VU1 microprograms through LLVM and generated C.

The input state and ABI mirror the existing ee_vu1_integer_ir_runtime
fixture. Its interpreter transcript is produced by audit_ee_ir.py.
No JIT dependency, duplicated VU instruction semantics or mocked runtime.
"""
import ctypes
import json
from pathlib import Path
import subprocess
import sys


def execute(library, case):
    module = ctypes.CDLL(str(library.resolve()))
    signature = ctypes.CFUNCTYPE(
        ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint16),
        ctypes.POINTER(ctypes.c_uint32), ctypes.POINTER(ctypes.c_uint32),
        ctypes.c_uint32, ctypes.c_uint32,
        ctypes.POINTER(ctypes.c_uint32), ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(ctypes.c_uint8),
        ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(ctypes.c_uint32),
        ctypes.c_void_p, ctypes.c_void_p,
        ctypes.POINTER(ctypes.c_uint32), ctypes.POINTER(ctypes.c_uint32),
        ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32))
    function = module.ee_vu1_program
    function.argtypes = signature._argtypes_
    function.restype = signature._restype_
    vi = (ctypes.c_uint16 * 16)(0, 0xfffe, 5)
    immediate = ctypes.c_uint32(0x12345678)
    tpc = ctypes.c_uint32(0)
    vf = (ctypes.c_uint32 * 128)()
    vf[3] = 0x3f800000
    vf[8:12] = [0x3f800000, 0x80000001, 0x7fffffff, 0xbf800000]
    vf[12:16] = [0x40000000, 0x80000000, 0x7f7fffff, 0x3f800000]
    vf[24:28] = [11, 22, 33, 44]
    vf[52:56] = [55, 66, 77, 88]
    vf[84:88] = [0x3f800001, 0xbf800001, 0x7fffffff, 0x00800000]
    vf[88:92] = [0x40000000, 0x3f800000, 0x80000000, 0x00800001]
    vf[103] = 0x12345678
    acc = (ctypes.c_uint32 * 4)(0x3f000000, 0xbf800000, 0x80000000, 0x7fffffff)
    mac = ctypes.c_uint32(0x1234)
    status = ctypes.c_uint32(0x30)
    clip = ctypes.c_uint32(0x345678)
    q = ctypes.c_uint32(0x3f800000)
    p = ctypes.c_uint32(0x12345678)
    r = ctypes.c_uint32(0x54321)
    data = (ctypes.c_uint8 * 16384)(
        *((i * 13 + (i >> 8)) & 255 for i in range(16384)))
    if case == "conversions":
        edges = [
            0, 0x80000000, 1, 0x807fffff, 0x00800000, 0x80800000,
            0x3f7fffff, 0xbf7fffff, 0x3f800000, 0xbf800000,
            0x3fc00000, 0xbfc00000, 0x4effffff, 0xceffffff,
            0x4f000000, 0xcf000000, 0x7fffffff, 0xffffffff,
            0x7f800000, 0xff800000, 0x00ffffff, 0x01000001,
            0x7ffffffe, 0x80000001, 0x01000000, 0x01000001,
            0x01ffffff, 0x02000001, 0xfeffffff, 0x3f000000,
            0x40000000, 0xc0000000,
        ]
        random = 0x12345678
        for i in range(128):
            random = (random * 1664525 + 1013904223) & 0xffffffff
            value = edges[i] if i < len(edges) else random
            offset = 0x3000 + i * 4
            data[offset:offset + 4] = value.to_bytes(4, "little")
    cycles = ctypes.c_uint32(0)
    last_pc = ctypes.c_uint32(0)
    acc_overflow = ctypes.c_uint32(0)
    steps = function(vi, ctypes.byref(immediate), ctypes.byref(tpc),
                     0x12345, 0x23456, vf, ctypes.byref(q),
                     ctypes.byref(mac), ctypes.byref(status), data,
                     ctypes.byref(cycles), ctypes.byref(last_pc), acc, ctypes.byref(clip), None, None,
                     ctypes.byref(p), ctypes.byref(r), None, ctypes.byref(acc_overflow))
    actual = [steps, cycles.value, tpc.value, immediate.value, last_pc.value,
              *vi, *vf, mac.value, status.value, clip.value, q.value, p.value, r.value, *acc, acc_overflow.value, *data]
    if case == "q":
        assert [vi[i] for i in (10, 11, 9, 13, 14)] == [0, 0, 0x820, 0x800, 0]
    print(" ".join(map(str, actual)))


def field_name(index):
    if index < 5:
        return ("steps", "cycles", "tpc", "i", "last_pc")[index]
    index -= 5
    if index < 16:
        return f"vi[{index}]"
    index -= 16
    if index < 128:
        return f"vf[{index // 4}][{index % 4}]"
    index -= 128
    if index < 6:
        return ("mac", "status", "clip", "q", "p", "r")[index]
    index -= 6
    if index < 4:
        return f"acc[{index}]"
    index -= 4
    if index == 0:
        return "acc_overflow_mask"
    return f"data[0x{index - 1:04x}]"


def compare(expected, actual, label):
    assert len(expected) == len(actual) == 16544, (label, len(expected), len(actual))
    differences = [(field_name(i), f"0x{a:x}", f"0x{b:x}")
                   for i, (a, b) in enumerate(zip(expected, actual)) if a != b]
    assert not differences, (label, len(differences), differences[:12])


def main(inventory, clang):
    report = json.loads((inventory / "inventory.json").read_text(encoding="utf-8"))
    names = [name for name in report["fixtures"] if name.startswith("vu1-")]
    assert len(names) == 13
    executions = 0
    for name in names:
        assert report["fixtures"][name]["converted"], name
        case = name.removeprefix("vu1-")
        expected = list(map(int, (inventory / f"{name}.interpreter.txt").read_text().split()))
        native = None
        for opt in ("-O0", "-O3"):
            for backend, suffix in (("llvm", ".ll"), ("c", ".c")):
                windows = sys.platform == "win32"
                extension = ".dll" if windows else ".so"
                library = inventory / f"{name}-{backend}-{opt[2:]}{extension}"
                source = inventory / f"{name}{suffix}"
                flags = ["-std=c23"] if backend == "c" else ["-Wno-override-module"]
                link_flags = (["-fuse-ld=lld", "-fms-runtime-lib=dll",
                               "-Wl,/export:ee_vu1_program"] if windows else ["-fPIC", "-Wl,-z,defs"])
                subprocess.run([clang, *flags, opt, "-shared", *link_flags,
                                str(source), "-o", str(library)],
                               check=True, timeout=180)
                label = f"{name} {backend} {opt}"
                # Isolate generated code crashes and nonterminating loops.
                result = subprocess.run([sys.executable, __file__, "--execute",
                                         str(library), case], check=True,
                                        capture_output=True, text=True, timeout=30)
                actual = list(map(int, result.stdout.split()))
                (inventory / f"{name}-{backend}-{opt[2:]}.txt").write_text(
                    result.stdout, encoding="utf-8")
                compare(expected, actual, label + " vs interpreter")
                if native is None:
                    native = actual
                else:
                    compare(native, actual, label + " vs LLVM O0")
                executions += 1
                print(f"{label}: {len(actual)} state/data fields PASS", flush=True)
    assert executions == 52
    print("VU1 differential execution: 13 fixtures, 52 interpreter comparisons, "
          "39 native LLVM comparisons PASS")


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--execute":
        execute(Path(sys.argv[2]), sys.argv[3])
    else:
        main(Path(sys.argv[1]).resolve(), sys.argv[2])
