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

    # P5u site attribution: a native program with a real CFG backedge.
    from vu1_site_analysis import analyse_sites, instrument_site
    site_fixture = """define dso_local i32 @ee_vu1_program_0(i32 %a, i32 %b) {
entry:
  br label %body_16
body_16:
  %result = call { i32, i1, i1, i32 } @vu_fmac(i32 2, i32 0, i32 %a, i32 %b, i1 false)
  br i1 false, label %body_16, label %done
done:
  %value = extractvalue { i32, i1, i1, i32 } %result, 0
  ret i32 %value
}
define internal { i32, i1, i1, i32 } @vu_fmac(i32 %kind, i32 %acc, i32 %a, i32 %b, i1 %flag) {
entry:
  %v = mul i32 %a, %b
  %r = insertvalue { i32, i1, i1, i32 } zeroinitializer, i32 %v, 0
  ret { i32, i1, i1, i32 } %r
}
"""
    site_audit = analyse_sites(site_fixture, 0)
    assert site_audit["sites"][0]["pc"] == 16
    assert site_audit["sites"][0]["loop_headers"] == ["body_16"]
    observed, detail = instrument_site(site_fixture, 0, (16, 0))
    assert detail["hoists_applied"] == 0
    if clang and sys.platform.startswith("linux"):
        with TemporaryDirectory() as temp:
            ll = Path(temp) / "site.ll"
            lib = Path(temp) / "site.so"
            ll.write_text(observed + wrapper, encoding="utf-8")
            subprocess.run([clang, "-shared", "-fPIC", "-O2", str(ll), "-o", str(lib)], check=True)
            native = ctypes.CDLL(str(lib))
            native.ee_vu1_program_0.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
            native.ee_vu1_program_0.restype = ctypes.c_uint32
            native.read_counts.argtypes = [ctypes.POINTER(ctypes.c_uint64)]
            native.read_counts.restype = None
            for lhs, rhs in [(0, 0), (0, 0), (3, 7), (7, 3), (3, 7), (0, 0)]:
                assert native.ee_vu1_program_0(lhs, rhs) == lhs * rhs
            counts = (ctypes.c_uint64 * 3)()
            native.read_counts(counts)
            assert list(counts) == [6, 1, 3]


    vector_site_fixture = """define dso_local i32 @ee_vu1_program_0(i32 %a, i32 %b) {
entry:
  %av = insertelement <4 x i32> zeroinitializer, i32 %a, i32 0
  %bv = insertelement <4 x i32> zeroinitializer, i32 %b, i32 0
  br label %body_24
body_24:
  %result = call { <4 x i32>, <4 x i1>, <4 x i1>, <4 x i32> } @vu_fmac4(i32 2, <4 x i32> zeroinitializer, <4 x i32> %av, <4 x i32> %bv, <4 x i1> zeroinitializer)
  %vec = extractvalue { <4 x i32>, <4 x i1>, <4 x i1>, <4 x i32> } %result, 0
  %value = extractelement <4 x i32> %vec, i32 0
  ret i32 %value
}
define internal { <4 x i32>, <4 x i1>, <4 x i1>, <4 x i32> } @vu_fmac4(i32 %kind, <4 x i32> %acc, <4 x i32> %a, <4 x i32> %b, <4 x i1> %flag) {
entry:
  %v = mul <4 x i32> %a, %b
  %r = insertvalue { <4 x i32>, <4 x i1>, <4 x i1>, <4 x i32> } zeroinitializer, <4 x i32> %v, 0
  ret { <4 x i32>, <4 x i1>, <4 x i1>, <4 x i32> } %r
}
"""
    vector_observed, vector_detail = instrument_site(vector_site_fixture, 0, (24, 0))
    assert vector_detail["selected_site"]["width"] == 128
    if clang and sys.platform.startswith("linux"):
        with TemporaryDirectory() as temp:
            ll = Path(temp) / "vector-site.ll"
            lib = Path(temp) / "vector-site.so"
            ll.write_text(vector_observed + wrapper, encoding="utf-8")
            subprocess.run([clang, "-shared", "-fPIC", "-O2", str(ll), "-o", str(lib)], check=True)
            native = ctypes.CDLL(str(lib))
            native.ee_vu1_program_0.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
            native.ee_vu1_program_0.restype = ctypes.c_uint32
            native.read_counts.argtypes = [ctypes.POINTER(ctypes.c_uint64)]
            native.read_counts.restype = None
            for lhs, rhs in [(3, 7), (3, 7), (5, 7), (7, 3), (3, 7)]:
                assert native.ee_vu1_program_0(lhs, rhs) == lhs * rhs
            counts = (ctypes.c_uint64 * 3)()
            native.read_counts(counts)
            assert list(counts) == [5, 1, 2]

    print("P5s/P5u exact ordered keys, site reuse, CFG and direct memory footprint fixtures passed")
    from vu1_mul_cache import instrument as cache_instrument, MODES, P5U_MODES
    vector_modes = (*MODES[:-2], "mul-cache-shared-256", "mul-cache-packed-256", MODES[-2])
    import random
    vector_source = (ROOT / "r5900/src/runtime/ee_vu_fmac4_ir.h").read_text(
        encoding="utf-8").split('R"IR(', 1)[1].split(')IR";', 1)[0]
    for mode in vector_modes:
        cached, metadata = cache_instrument(vector_source, 0, mode)
        assert metadata["exact_ordered_key"] and metadata["thread_local"]
        assert "label %hit, label %miss" in cached
        assert "thread_local global" in cached
        assert "call " in cached and "@p5t_exact_" in cached
        rejected(lambda: cache_instrument(cached, 0, mode))
    scalar = """define internal { i32, i1, i1 } @ee_cop1_mul_bits(i32 %a, i32 %b) alwaysinline {
entry:
  %p = mul i32 %a, %b
  %r = insertvalue { i32, i1, i1 } zeroinitializer, i32 %p, 0
  ret { i32, i1, i1 } %r
}
define i32 @scalar(i32 %a, i32 %b) {
entry:
  br label %product
product:
  %p = call { i32, i1, i1 } @ee_cop1_mul_bits(i32 %a, i32 %b)
  %v = extractvalue { i32, i1, i1 } %p, 0
  ret i32 %v
}
"""
    scalar_ir, scalar_info = cache_instrument(scalar, 0, "scalar-reuse")
    assert scalar_info["ordered_key_bits"] == 64
    assert "call void @p5t_scalar_observe(i32 %a, i32 %b)" in scalar_ir
    if clang and sys.platform.startswith("linux"):
        wrappers = """
define void @probe_mul(ptr %a, ptr %b, ptr %out) {
entry:
  %av = load <4 x i32>, ptr %a, align 1
  %bv = load <4 x i32>, ptr %b, align 1
  %r = call { <4 x i32>, <4 x i1>, <4 x i1> } @vu_mul4(<4 x i32> %av, <4 x i32> %bv)
  %bits = extractvalue { <4 x i32>, <4 x i1>, <4 x i1> } %r, 0
  %o = extractvalue { <4 x i32>, <4 x i1>, <4 x i1> } %r, 1
  %u = extractvalue { <4 x i32>, <4 x i1>, <4 x i1> } %r, 2
  %ov = zext <4 x i1> %o to <4 x i32>
  %uv = zext <4 x i1> %u to <4 x i32>
  %p1 = getelementptr i32, ptr %out, i32 4
  %p2 = getelementptr i32, ptr %out, i32 8
  store <4 x i32> %bits, ptr %out, align 1
  store <4 x i32> %ov, ptr %p1, align 1
  store <4 x i32> %uv, ptr %p2, align 1
  ret void
}
define void @probe_booth(ptr %a, ptr %b, ptr %full, i32 %mask, ptr %out) {
entry:
  %av = load <4 x i32>, ptr %a, align 1
  %bv = load <4 x i32>, ptr %b, align 1
  %fv = load <4 x i64>, ptr %full, align 1
  %m4 = trunc i32 %mask to i4
  %mv = bitcast i4 %m4 to <4 x i1>
  %r = call <4 x i64> @vu_mul_correct4(<4 x i32> %av, <4 x i32> %bv, <4 x i64> %fv, <4 x i1> %mv)
  store <4 x i64> %r, ptr %out, align 1
  ret void
}
"""
        with TemporaryDirectory() as temp:
            folder = Path(temp)
            def compile_native(name, source):
                ir = folder / (name + ".ll")
                lib = folder / (name + ".so")
                ir.write_text(source, encoding="utf-8")
                subprocess.run([clang, "-O3", "-shared", "-fPIC", "-Wno-override-module",
                                str(ir), "-o", str(lib)], check=True)
                return ctypes.CDLL(str(lib))
            reference = compile_native("original", vector_source + wrappers)
            candidates = []
            for mode in vector_modes:
                cached, _ = cache_instrument(vector_source, 0, mode)
                # Only the test build counts actual hit-path execution.
                assert cached.count("\nhit:\n") == 1
                cached = ("@test_hits = internal thread_local global i64 0\n" +
                          cached.replace("\nhit:\n", "\nhit:\n"
                              "  %test_old = load i64, ptr @test_hits\n"
                              "  %test_new = add i64 %test_old, 1\n"
                              "  store i64 %test_new, ptr @test_hits\n", 1) +
                          "\ndefine i64 @hit_count() {\nentry:\n"
                          "  %v = load i64, ptr @test_hits\n  ret i64 %v\n}\n")
                lib = compile_native(mode, cached + wrappers)
                lib.hit_count.restype = ctypes.c_uint64
                candidates.append((mode, lib))
            u32, u64 = ctypes.c_uint32, ctypes.c_uint64
            for lib in [reference, *(lib for _, lib in candidates)]:
                lib.probe_mul.argtypes = [ctypes.POINTER(u32)] * 3
                lib.probe_mul.restype = None
                lib.probe_booth.argtypes = [ctypes.POINTER(u32), ctypes.POINTER(u32),
                                           ctypes.POINTER(u64), u32, ctypes.POINTER(u64)]
                lib.probe_booth.restype = None
            rng = random.Random(0x5900)
            edges = [0, 1, 0x007fffff, 0x00800000, 0x80000000, 0x3f800000,
                     0xbf800000, 0x7f800000, 0x7fffffff, 0xffffffff]
            for i in range(4096):
                a = (u32 * 4)(*(rng.choice(edges) if i < 256 else rng.getrandbits(32) for _ in range(4)))
                b = (u32 * 4)(*(rng.choice(edges) if i < 256 else rng.getrandbits(32) for _ in range(4)))
                expected = (u32 * 12)()
                reference.probe_mul(a, b, expected)
                for mode, lib in candidates:
                    actual = (u32 * 12)()
                    for _ in range(2):
                        lib.probe_mul(a, b, actual)
                        assert list(actual) == list(expected), (mode, i)
                # Revisit the same mantissas with different masks and products.
                # This verifies that the correction cache keys every argument.
                if i < 512:
                    ma = (u32 * 4)(*(0x800000 | (v & 0x7fffff) for v in a))
                    mb = (u32 * 4)(*(0x800000 | (v & 0x7fffff) for v in b))
                    for mask in (0, 1, 5, 15):
                        for delta in (0, 32768):
                            full = (u64 * 4)(*(ma[j] * mb[j] + delta for j in range(4)))
                            expected64, actual64 = (u64 * 4)(), (u64 * 4)()
                            reference.probe_booth(ma, mb, full, mask, expected64)
                            booth = candidates[-1][1]
                            for _ in range(2):
                                booth.probe_booth(ma, mb, full, mask, actual64)
                                assert list(actual64) == list(expected64)
            assert all(lib.hit_count() >= 4096 for _, lib in candidates)
            scalar_native = compile_native("scalar-reuse", scalar_ir + wrapper)
            scalar_native.scalar.argtypes = [u32, u32]
            scalar_native.scalar.restype = u32
            scalar_native.read_counts.argtypes = [ctypes.POINTER(u64)]
            scalar_native.read_counts.restype = None
            assert scalar_native.scalar(3, 7) == scalar_native.scalar(3, 7) == 21
            assert scalar_native.scalar(7, 3) == 21
            counts = (u64 * 3)()
            scalar_native.read_counts(counts)
            assert list(counts) == [3, 1, 1]

            # Test the actual integer PS2 helper, including range flags, not a host float substitute.
            scalar_source = "\n".join(
                (ROOT / path).read_text(encoding="utf-8").split('R"IR(', 1)[1].split(')IR";', 1)[0]
                for path in ("r5900/src/llvm/ee_cop1_add_ir.h", "r5900/src/llvm/ee_cop1_mul_ir.h"))
            scalar_source += """
define void @probe_scalar(i32 %a, i32 %b, ptr %out) {
entry:
  br label %product
product:
  %p = call { i32, i1, i1 } @ee_cop1_mul_bits(i32 %a, i32 %b)
  %bits = extractvalue { i32, i1, i1 } %p, 0
  %o = extractvalue { i32, i1, i1 } %p, 1
  %u = extractvalue { i32, i1, i1 } %p, 2
  %ov = zext i1 %o to i32
  %uv = zext i1 %u to i32
  %p1 = getelementptr i32, ptr %out, i32 1
  %p2 = getelementptr i32, ptr %out, i32 2
  store i32 %bits, ptr %out, align 4
  store i32 %ov, ptr %p1, align 4
  store i32 %uv, ptr %p2, align 4
  ret void
}
"""
            scalar_reference = compile_native("scalar-original", scalar_source)
            scalar_reference.probe_scalar.argtypes = [u32, u32, ctypes.POINTER(u32)]
            scalar_reference.probe_scalar.restype = None
            for mode in P5U_MODES[:3]:
                transformed, detail = cache_instrument(scalar_source, 0, mode)
                assert detail["entry_bytes"] == 16 and detail["key_bits"] == 64
                rejected(lambda: cache_instrument(transformed, 0, mode))
                transformed = ("@test_hits = internal thread_local global i64 0\n" +
                    transformed.replace("\nhit:\n", "\nhit:\n"
                        "  %test_old = load i64, ptr @test_hits\n"
                        "  %test_new = add i64 %test_old, 1\n"
                        "  store i64 %test_new, ptr @test_hits\n", 1) +
                    "\ndefine i64 @hit_count() {\nentry:\n"
                    "  %v = load i64, ptr @test_hits\n  ret i64 %v\n}\n")
                native = compile_native(mode, transformed)
                native.probe_scalar.argtypes = [u32, u32, ctypes.POINTER(u32)]
                native.probe_scalar.restype = None
                native.hit_count.restype = u64
                pairs = [(a, b) for a in edges for b in edges]
                pairs += [(rng.getrandbits(32), rng.getrandbits(32)) for _ in range(4096)]
                for a, b in pairs:
                    for lhs, rhs in ((a, b), (b, a)):
                        expected, actual = (u32 * 3)(), (u32 * 3)()
                        scalar_reference.probe_scalar(lhs, rhs, expected)
                        for _ in range(2):
                            native.probe_scalar(lhs, rhs, actual)
                            assert list(actual) == list(expected), (mode, lhs, rhs)
                assert native.hit_count() >= 2 * len(pairs)
    print("P5t/P5u exact vector/Booth and scalar cache differential fixtures passed")

    from run_gameplay_throughput import gameplay_window, recording_script, scripted_polls
    recording = ("PAD0 input: 1 1 65 5 5 0 128 128 128 128\n"
                 "PAD0 input: 2 2 65 5 5 16384 128 128 128 128\n"
                 "PAD0 input: 3 3 65 5 5 16384 128 128 128 128\n"
                 "PAD0 input: 4 4 65 5 5 8 128 128 128 128\n"
                 "PAD0 input summary: record 4\n")
    assert recording_script(recording) == "2:2:cross,4:1:start"
    rejected(lambda: recording_script(recording.replace("128 128 128 128", "129 128 128 128")))
    rejected(lambda: recording_script(recording.replace("record 4", "record 3")))
    rejected(lambda: recording_script(recording.replace("3 3 65", "3 1 65")))
    pad = b"IOP SIO2 pad0 script: polls=4 scripted_polls=3 steps=2\n"
    assert scripted_polls(pad, 4)["scripted_polls"] == 3
    rejected(lambda: scripted_polls(pad, 5))
    rejected(lambda: scripted_polls(pad.replace(b"scripted_polls=3", b"scripted_polls=0"), 4))
    raw = (b"EE progress: dispatched=10 pc=0x1 elapsed_ms=1000 test fields=10\n"
           b"EE progress presents: dispatched=10 presents=8\n"
           b"EE progress: dispatched=20 pc=0x2 elapsed_ms=2000 test fields=30\n"
           b"EE progress presents: dispatched=20 presents=26\n"
           b"EE progress: dispatched=30 pc=0x3 elapsed_ms=3000 test fields=50\n"
           b"EE progress presents: dispatched=30 presents=44\n")
    metrics = gameplay_window(raw, 10, 50)
    assert metrics["guest_fields_per_second"] == 20
    assert metrics["presents_per_second"] == 18
    rejected(lambda: gameplay_window(raw, 10, 70))
    rejected(lambda: gameplay_window(raw.replace(b"presents=26", b"presents=2"), 10, 50))
    rejected(lambda: gameplay_window(raw.replace(b"EE progress presents: dispatched=20 presents=26\n", b""), 10, 50))

    print("Gameplay field-window and presentation progress fixtures passed")
    print("P5p/P5q accounting, VU1 provenance, flag folding and asynchronous gate fixtures passed")
