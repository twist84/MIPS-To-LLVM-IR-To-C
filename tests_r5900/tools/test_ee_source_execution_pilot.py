#!/usr/bin/env python3
"""Exercise source-mode metadata admission and exact static inventory validation."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from ee_source_execution_pilot import owner, SOURCE_MODES
from vu1_register_pilot import validate_pair, sha, verify_regenerated_control, successor_link_hits, NoNativeChange
from run_ee_source_execution_matrix import winning_configuration
from collect_ee_hot_ir import collect
from replay_ee_dedup_experiment import late_execution_window, execution_report_digest
import zipfile
import hashlib


def rejected(fn):
    try:
        fn()
    except (ValueError, OSError, KeyError):
        return
    raise AssertionError("invalid input accepted")


def fixture(root, mask, reference=None):
    root.mkdir()
    (root / "ir").mkdir()
    obj = root / "program_0.o"
    ir = root / "ir" / "program_0.ll"
    obj.write_bytes(b"candidate" if mask else b"control")
    ir.write_text("candidate" if mask else "control")
    (root / "table.o").write_bytes(b"registration")
    p = root / "vu1-static-receipt.json"
    p.write_text(json.dumps({
        "compiler": "test", "compiler_flags": ["-O3"],
        "scalar_readiness": False, "profile_mul_corrections": False,
        "register_pilots": mask, "interpreter_only": [],
        "matched_static_receipt_sha256": sha(reference) if reference else None,
        "table_sha256": sha(root / "table.o"),
        "programs": [{"capture": "0000-test.bin", "capture_sha256": "capture",
                      "entry_pc": 0, "object": obj.name,
                      "object_sha256": sha(obj), "ir_sha256": sha(ir)}],
    }))
    return p


if __name__ == "__main__":
    assert set(SOURCE_MODES.values()) == {1, 2, 4, 7}
    assert owner({"vaddr": "0x100", "host_symbol": "a", "block_pcs": ["0x100", "0x104"]}) == (
        256, "a", (256, 260))
    with TemporaryDirectory() as temp:
        root = Path(temp)
        a = fixture(root / "a", 0)
        # Real legacy receipts omit the optional scalar-readiness field.
        data = json.loads(a.read_bytes())
        for key in ("scalar_readiness", "register_pilots", "profile_mul_corrections"):
            del data[key]
        a.write_text(json.dumps(data))
        reproduced = fixture(root / "reproduced", 0, a)
        assert verify_regenerated_control(a, reproduced)["programs"] == 1
        mismatched = fixture(root / "mismatch", 1, a)
        rejected(lambda: verify_regenerated_control(a, mismatched))
        b = fixture(root / "b", 3, a)
        assert validate_pair(a, b)["changed_objects"] == 1
        (b.parent / "program_0.o").write_bytes(b"tamper")
        rejected(lambda: validate_pair(a, b))
        (b.parent / "program_0.o").write_bytes(b"candidate")
        data = json.loads(b.read_bytes())
        data["programs"][0]["entry_pc"] = 8
        b.write_text(json.dumps(data))
        rejected(lambda: validate_pair(a, b))
    for eol in (b"\n", b"\r\n"):
        assert successor_link_hits(b"prefix" + eol + b"EE successor link hits: 30482758" + eol) == 30482758
    for raw in (b"", b"EE successor link hits: 0\n",
                b"EE successor link hits: 1\nEE successor link hits: 2\n"):
        rejected(lambda: successor_link_hits(raw))
    for mac in range(65536):
        fold = mac | (mac >> 1)
        nibble = (fold | (fold >> 2)) & 0x1111
        actual = (nibble | (nibble >> 3) | (nibble >> 6) | (nibble >> 9)) & 15
        expected = sum(1 << group for group in range(4) if mac & (15 << (group * 4)))
        assert actual == expected, (mac, actual, expected)
    assert winning_configuration({
        "source-accounting": {"repeatable_gain": True},
        "vu1-ready-prune": {"repeatable_gain": True},
        "vu1-fixed-stalls": {"repeatable_gain": False},
        "vu1-deferred-mac": {"repeatable_gain": True},
    }) == (["source-accounting", "vu1-ready-prune", "vu1-deferred-mac"], True, 20)
    with TemporaryDirectory() as temp:
        root = Path(temp)
        a = fixture(root / "a", 0)
        b = fixture(root / "b", 124, a)
        assert validate_pair(a, b)["register_pilots"] == 124
        c = fixture(root / "c", 4, a)
        (c.parent / "program_0.o").write_bytes(b"control")
        data = json.loads(c.read_bytes())
        data["programs"][0]["object_sha256"] = sha(c.parent / "program_0.o")
        c.write_text(json.dumps(data))
        try:
            validate_pair(a, c)
        except NoNativeChange:
            pass
        else:
            raise AssertionError("identical native candidate was not detected")
    with TemporaryDirectory() as temp:
        root = Path(temp)
        ir = root / "ir"
        ir.mkdir()
        metadata = json.dumps({"functions": [
            {"vaddr": "0x100", "ir_path": "first.ll", "block_pcs": ["0x100"]},
            {"vaddr": "0x200", "ir_path": "second.ll", "block_pcs": ["0x200"]},
        ]}).encode()
        (ir / "ee_functions.json").write_bytes(metadata)
        modules = {}
        for name in ("first.ll", "second.ll"):
            (ir / name).write_bytes(name.encode())
            modules[name] = sha(ir / name)
        md = hashlib.sha256(metadata).hexdigest()
        cache = {"metadata_sha256": md, "ir_hashes": modules}
        (root / "translation-cache.json").write_text(json.dumps(cache))
        profile = (b"pc,calls,dispatches,instructions,idle_charged,native_boundary_ns,nested_ns\n"
                   b"0x100,5,5,50,0,100,0\n0x200,3,3,30,0,50,0\n")
        replay = root / "profile.zip"
        with zipfile.ZipFile(replay, "w") as z:
            z.writestr("first-boot.json.pc-profile.csv", profile)
            z.writestr("translation-cache.json", json.dumps(cache))
            z.writestr("replay-provenance.json", json.dumps({"git_head": "test"}))
        selection = root / "selection.zip"
        assert len(collect(replay, ir, selection, 1)["modules"]) == 1
        expanded = root / "expanded.zip"
        assert len(collect(selection, ir, expanded, 2)["modules"]) == 2
        (ir / "second.ll").write_bytes(b"tampered")
        rejected(lambda: collect(selection, ir, root / "bad.zip", 2))
    with TemporaryDirectory() as temp:
        progress = Path(temp) / "stderr.log"
        def sample(dispatch, ms, fields):
            return (f"EE progress: dispatched={dispatch} pc=0x00100000 "
                    f"elapsed_ms={ms:.1f} native_ms=1.0 report_ms=1.0 fields={fields}\n")
        first = sample(27500000, 10000, 1000)
        last = sample(40000000, 30000, 1600)
        progress.write_text(first + "EE progress presents: dispatched=27500000 presents=1000\n" +
                            last + "EE progress presents: dispatched=40000000 presents=1570\n")
        window = late_execution_window(progress, 40000000, require_presents=True)
        assert window["presents_per_second"] == 28.5
        assert window["guest_fields_per_second"] == 30
        assert window["dispatches_per_second"] == 625000
        progress.write_text(first + last)
        rejected(lambda: late_execution_window(progress, 40000000, require_presents=True))
        progress.write_text(last + first)
        rejected(lambda: late_execution_window(progress, 40000000))
        progress.write_text(first)
        rejected(lambda: late_execution_window(progress, 40000000))
    report = {"runtime_profile": {"schema": "ee-runtime-profile-v1", "wall_ns": 10},
              "vu1_aot": {"program_profiles": []},
              "vu1_worker": {key: 0 for key in (
                  "worker_execution_ns", "worker_queue_ns", "compiled_exclusive_ns",
                  "xgkick_exclusive_ns", "controller_wait_ns", "ee_native_overlap_wall_ns")},
              "guest_instruction_attempts": 123}
    import copy
    altered = copy.deepcopy(report)
    altered["runtime_profile"]["wall_ns"] = 20
    altered["vu1_worker"]["worker_execution_ns"] = 7
    assert execution_report_digest(report, True) == execution_report_digest(altered, True)
    altered["guest_instruction_attempts"] += 1
    assert execution_report_digest(report, True) != execution_report_digest(altered, True)
    from vu1_reuse_probe import instrument, mixed_table, code_identity
    from run_p5s_reuse import differing_fields
    import ctypes
    import shutil
    import subprocess
    assert code_identity('@vu1_code = private constant [1 x i8] c"\\00"') == "af63bd4c8601b7df"
    rejected(lambda: code_identity('@vu1_code = private constant [2 x i8] c"\\00"'))
    table = mixed_table(3, {1})
    assert table.count("ptr null") == 2
    assert "ptr @ee_vu1_program_1, ptr @ee_vu1_mul_profile_1" in table
    assert differing_fields({"worker": {"polls": 3}}, {"worker": {"polls": 5}}) == {
        "worker.polls": [3, 5]}
    mul = """define internal { <4 x i32>, <4 x i1>, <4 x i1> } @vu_mul4(<4 x i32> %lhs, <4 x i32> %rhs) alwaysinline {
entry:
  %value = mul <4 x i32> %lhs, %rhs
  %r = insertvalue { <4 x i32>, <4 x i1>, <4 x i1> } zeroinitializer, <4 x i32> %value, 0
  ret { <4 x i32>, <4 x i1>, <4 x i1> } %r
}
define i32 @probe(i32 %a, i32 %b) {
entry:
  %av0 = insertelement <4 x i32> zeroinitializer, i32 %a, i32 0
  %bv0 = insertelement <4 x i32> zeroinitializer, i32 %b, i32 0
  %av = shufflevector <4 x i32> %av0, <4 x i32> zeroinitializer, <4 x i32> zeroinitializer
  %bv = shufflevector <4 x i32> %bv0, <4 x i32> zeroinitializer, <4 x i32> zeroinitializer
  %r = call { <4 x i32>, <4 x i1>, <4 x i1> } @vu_mul4(<4 x i32> %av, <4 x i32> %bv)
  %v = extractvalue { <4 x i32>, <4 x i1>, <4 x i1> } %r, 0
  %lane = extractelement <4 x i32> %v, i32 0
  ret i32 %lane
}
"""
    mem = """define dso_local hidden i32 @ee_vu1_program_0(ptr %data) {
entry:
  %p0 = getelementptr i8, ptr %data, i32 0
  %a = load i32, ptr %p0, align 1
  %p1 = getelementptr i8, ptr %data, i32 0
  store i32 9, ptr %p1, align 1
  %p2 = getelementptr i8, ptr %data, i32 4
  store i32 7, ptr %p2, align 1
  %p3 = getelementptr i8, ptr %data, i32 4
  %b = load i32, ptr %p3, align 1
  %p4 = getelementptr i8, ptr %data, i32 0
  %c = load i32, ptr %p4, align 1
  %sum = add i32 %a, %b
  ret i32 %sum
}
define i32 @probe(ptr %data) {
entry:
  %v = call i32 @ee_vu1_program_0(ptr %data)
  ret i32 %v
}
"""
    observed_mul, detail = instrument(mul, 0, "mul-reuse")
    assert detail["static_vector_mul_call_sites"] == 1
    assert "icmp eq i128" in observed_mul and "@p5s_cache2" in observed_mul
    observed_mem, detail = instrument(mem, 0, "memory-footprint")
    assert detail["direct_load_sites"] == 3 and detail["direct_store_sites"] == 2
    rejected(lambda: instrument(mem.replace("ret i32 %sum", "call void @unknown(ptr %data)\n  ret i32 %sum"),
                                0, "memory-footprint"))
    rejected(lambda: instrument(observed_mul, 0, "mul-reuse"))
    # Exercise actual generated instructions when Clang is available on Linux.
    # The fixture uses only opaque-pointer LLVM IR and no production dependencies.
    clang = shutil.which("clang")
    if clang and sys.platform.startswith("linux"):
        wrapper = """
define void @read_counts(ptr %out) {
entry:
  call void @ee_vu1_mul_profile_0(ptr %out)
  ret void
}
"""
        with TemporaryDirectory() as temp:
            for mode, source in (("mul", observed_mul), ("mem", observed_mem)):
                ir = Path(temp) / (mode + ".ll")
                lib = Path(temp) / (mode + ".so")
                ir.write_text(source + wrapper)
                subprocess.run([clang, "-O2", "-shared", "-fPIC", "-Wno-override-module",
                                str(ir), "-o", str(lib)], check=True)
                native = ctypes.CDLL(str(lib))
                counts = (ctypes.c_uint64 * 3)()
                native.read_counts.argtypes = [ctypes.POINTER(ctypes.c_uint64)]
                native.read_counts.restype = None
                if mode == "mul":
                    native.probe.argtypes = [ctypes.c_int32, ctypes.c_int32]
                    native.probe.restype = ctypes.c_int32
                    assert native.probe(3, 7) == native.probe(3, 7) == 21
                    assert native.probe(7, 3) == 21  # ordered inputs are distinct
                    native.read_counts(counts)
                    assert list(counts) == [3, 1, 1]
                else:
                    native.probe.argtypes = [ctypes.POINTER(ctypes.c_uint32)]
                    native.probe.restype = ctypes.c_int32
                    data = (ctypes.c_uint32 * 4096)()
                    data[0] = 5
                    assert native.probe(data) == 12
                    assert native.probe(data) == 16
                    native.read_counts(counts)
                    assert list(counts) == [2, 2, 4]
    print("P5s exact ordered multiply keys, mixed table and direct memory footprint fixtures passed")
    print("P5p/P5q accounting, VU1 provenance, flag folding and asynchronous gate fixtures passed")
