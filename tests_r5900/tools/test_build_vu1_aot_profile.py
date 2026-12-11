#!/usr/bin/env python3
"""Check opt-in VU1 multiply profile IR instrumentation."""
import importlib.util
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "build_vu1_aot", ROOT / "tools_r5900" / "build_vu1_aot.py")
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


def main():
    source = """define internal { <4 x i32>, <4 x i1>, <4 x i1> } @vu_mul4(<4 x i32> %lhs, <4 x i32> %rhs) alwaysinline {
entry:
  %mask = bitcast <4 x i1> zeroinitializer to i4
  %any = icmp ne i4 %mask, 0
  br i1 %any, label %correct, label %normalize
correct:
  %result = call <4 x i64> @vu_mul_correct4(<4 x i32> zeroinitializer, <4 x i32> zeroinitializer, <4 x i64> zeroinitializer, <4 x i1> zeroinitializer)
  br label %normalize
normalize:
  ret { <4 x i32>, <4 x i1>, <4 x i1> } zeroinitializer
}
"""
    import sys
    sys.path.insert(0, str(ROOT / "tools_r5900"))
    from vu1_shortcut import transform
    native = transform(source)
    profiled = transform(source, True)
    assert "fmul <4 x float>" in native
    assert "atomicrmw" not in native
    assert "@vu_mul4_exact(" in native
    assert source.replace("@vu_mul4(", "@vu_mul4_exact(", 1) in native
    assert profiled.count("atomicrmw add") == 3
    assert "@ee_vu1_shortcut_profile(" in profiled
    for invalid in ("define void @missing() { ret void }\n", native, source + source):
        try:
            transform(invalid)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid shortcut IR accepted")
    from vu1_native_add import SIGNATURE as ADD_SIGNATURE, transform as add
    add_source = ADD_SIGNATURE + """entry:
  %leading = call <4 x i32> @vu_clz26_4(<4 x i32> zeroinitializer)
  %underflow = icmp eq <4 x i32> %leading, zeroinitializer
  ret { <4 x i32>, <4 x i1>, <4 x i1> } zeroinitializer
}
"""
    combined = add(native + add_source)
    assert "fmul <4 x float>" in combined and "fadd <4 x float>" in combined
    assert add_source.replace("@vu_add4(", "@vu_add4_exact(", 1) in combined
    assert "atomicrmw" not in combined
    assert "@ee_vu1_add_shortcut_profile(" in add(profiled + add_source, True)
    try:
        add(combined)
    except ValueError:
        pass
    else:
        raise AssertionError("duplicate native add transformation accepted")
    instrumented = MODULE.instrument_mul_corrections(source)
    required = (
        "@vu_mul_profile_counts = internal global [3 x i64]",
        "declare i4 @llvm.ctpop.i4(i4)",
        "%vu_mul_profile_call_new = add i64 %vu_mul_profile_call_old, 1",
        "%vu_mul_profile_correct_new = add i64 %vu_mul_profile_correct_old, 1",
        "call i4 @llvm.ctpop.i4(i4 %mask)",
        "@ee_vu1_mul_profile(ptr %out)",
    )
    if any(item not in instrumented for item in required):
        raise SystemExit("profile instrumentation missed a counter or accessor")
    if instrumented.count("%vu_mul_profile_call_new =") != 1:
        raise SystemExit("mul4 call counter was injected more than once")
    try:
        MODULE.instrument_mul_corrections("define void @missing() { ret void }\n")
    except ValueError:
        pass
    else:
        raise SystemExit("profile instrumentation accepted IR without vu_mul4")
    for abi in (20, 0x80000018):
        metadata = f"@vu1_metadata = private constant [5 x i32] [i32 {abi}, i32 0, i32 2, i32 2, i32 16]\n"
        assert MODULE.module_abi(metadata) == abi
        for invalid in ("", metadata + metadata, metadata.replace(str(abi), "21", 1)):
            try:
                MODULE.module_abi(invalid)
            except ValueError:
                pass
            else:
                raise AssertionError("invalid module ABI accepted")
    import json
    from tempfile import TemporaryDirectory
    with TemporaryDirectory() as temp:
        root = Path(temp)
        capture = root / "0620-test.bin"
        capture.write_bytes(bytes(16384))
        receipt = root / "receipt.json"
        receipt.write_text(json.dumps({"programs": [{
            "capture": capture.name, "capture_sha256": MODULE.digest(capture),
            "entry_pc": 0x620}]}))
        assert MODULE.matching_static_captures(root, receipt) == [capture]
        capture.write_bytes(b"changed")
        try:
            MODULE.matching_static_captures(root, receipt)
        except ValueError:
            pass
        else:
            raise AssertionError("changed static capture accepted")
    import struct
    with TemporaryDirectory() as temp:
        root = Path(temp)
        first, second = root / "a.obj", root / "b.obj"
        # Standard x64 COFF header and one section header.
        header = struct.pack("<HHIIIHH", 0x8664, 1, 123, 0, 0, 0, 0)
        first.write_bytes(header + bytes(40) + b"payload")
        second.write_bytes(header[:4] + struct.pack("<I", 456) + header[8:] +
                           bytes(40) + b"payload")
        assert MODULE.digest(first) != MODULE.digest(second)
        assert MODULE.table_object_identity(first) == MODULE.table_object_identity(second)
        second.write_bytes(second.read_bytes()[:-1] + b"X")
        assert MODULE.table_object_identity(first) != MODULE.table_object_identity(second)
        second.write_bytes(b"invalid")
        try:
            MODULE.table_object_identity(second)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid COFF table accepted")
        elf = root / "table.o"
        elf.write_bytes(b"ELF fixture")
        assert MODULE.table_object_identity(elf) == MODULE.digest(elf)
    print("VU1 multiply correction profile instrumentation: PASS")


if __name__ == "__main__":
    main()
