#!/usr/bin/env python3
"""Differential exact vector discard tests on production arithmetic templates."""

import ctypes
from pathlib import Path
import random
import re
import sys

import llvmlite.binding as llvm

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from ee_vector_discard import SHAPE, helper, vector_discard
from vu1_packed_correction import packed_correction
from build_ee_fmac_inline_experiment import packed_vu0


def template(path):
    return (ROOT / "r5900" / path).read_text(encoding="utf-8").split('R"IR(', 1)[1].split(')IR"', 1)[0]


def arithmetic():
    text = (template("src/runtime/ee_vu_fmac4_ir.h") +
            template("src/llvm/ee_cop1_mul_ir.h"))
    names = ("vu_mul4", "vu_add4", "vu_clz26_4", "vu_mul_correct4",
             "vu_mul_booth_row4", "vu_mul_csa4",
             "ee_cop1_mul_correct", "ee_cop1_booth_row", "ee_cop1_mul_csa")
    return "\n".join([line for line in text.splitlines() if line.startswith("declare ")] +
                     [helper(text, name) for name in names])


WRAPPER = f"""
define void @probe(ptr %a, ptr %b, ptr %out, i32 %kind) {{
entry:
  %av = load <4 x i32>, ptr %a, align 4
  %bv = load <4 x i32>, ptr %b, align 4
  %mul = icmp eq i32 %kind, 0
  br i1 %mul, label %m, label %add
m:
  %mv = call {SHAPE} @vu_mul4(<4 x i32> %av, <4 x i32> %bv)
  br label %done
add:
  %sub = icmp eq i32 %kind, 2
  %sv = call {SHAPE} @vu_add4(<4 x i32> %av, <4 x i32> %bv, i1 %sub)
  br label %done
done:
  %v = phi {SHAPE} [%mv, %m], [%sv, %add]
  %bits = extractvalue {SHAPE} %v, 0
  %o = extractvalue {SHAPE} %v, 1
  %u = extractvalue {SHAPE} %v, 2
  %oi = zext <4 x i1> %o to <4 x i32>
  %ui = zext <4 x i1> %u to <4 x i32>
  %p1 = getelementptr i32, ptr %out, i32 4
  %p2 = getelementptr i32, ptr %out, i32 8
  store <4 x i32> %bits, ptr %out, align 4
  store <4 x i32> %oi, ptr %p1, align 4
  store <4 x i32> %ui, ptr %p2, align 4
  ret void
}}

define void @correct4_probe(ptr %ma_ptr, ptr %mb_ptr, ptr %full_ptr,
                            ptr %needs_ptr, ptr %out) {{
entry:
  %ma = load <4 x i32>, ptr %ma_ptr, align 4
  %mb = load <4 x i32>, ptr %mb_ptr, align 4
  %full = load <4 x i64>, ptr %full_ptr, align 8
  %needs_bits = load <4 x i32>, ptr %needs_ptr, align 4
  %needs = icmp ne <4 x i32> %needs_bits, zeroinitializer
  %result = call <4 x i64> @vu_mul_correct4(<4 x i32> %ma,
      <4 x i32> %mb, <4 x i64> %full, <4 x i1> %needs)
  store <4 x i64> %result, ptr %out, align 8
  ret void
}}

define i64 @scalar_correct_probe(i32 %ma, i32 %mb, i64 %full) {{
  %result = call i64 @ee_cop1_mul_correct(i32 %ma, i32 %mb, i64 %full)
  ret i64 %result
}}
"""


def compile_probe(text, opt):
    module = llvm.parse_assembly(text + WRAPPER)
    machine = llvm.Target.from_default_triple().create_target_machine(
        cpu=llvm.get_host_cpu_name(), features=llvm.get_host_cpu_features().flatten(),
        opt=opt)
    module.triple = llvm.get_default_triple()
    module.data_layout = str(machine.target_data)
    module.verify()
    if opt:
        with llvm.create_pipeline_tuning_options(opt) as tuning:
            with llvm.create_pass_builder(machine, tuning) as builder:
                with builder.getModulePassManager() as passes:
                    passes.run(module, builder)
    module.verify()
    engine = llvm.create_mcjit_compiler(module, machine)
    engine.finalize_object()
    address = engine.get_function_address("probe")
    assert address
    function = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p,
                                ctypes.c_void_p, ctypes.c_uint32)(address)
    correction_address = engine.get_function_address("correct4_probe")
    scalar_correction_address = engine.get_function_address("scalar_correct_probe")
    assert correction_address and scalar_correction_address
    correction = ctypes.CFUNCTYPE(None, *([ctypes.c_void_p] * 5))(correction_address)
    scalar_signature = ctypes.CFUNCTYPE(ctypes.c_uint64, ctypes.c_uint32,
                                        ctypes.c_uint32, ctypes.c_uint64)
    scalar_correction = scalar_signature(scalar_correction_address)
    return engine, function, correction, scalar_correction


def run():
    llvm.initialize_native_target()
    llvm.initialize_native_asmprinter()
    raw = arithmetic()
    candidate, names = vector_discard(raw.encode("utf-8"))
    assert names == ["vu_mul4", "vu_add4"]
    try:
        vector_discard(candidate)
    except ValueError:
        pass
    else:
        raise AssertionError("reapplying the transform should be refused")
    rng = random.Random(257)
    lanes = ctypes.c_uint32 * 4
    results = ctypes.c_uint32 * 12
    x, y, a, b = lanes(), lanes(), results(), results()
    count = 0
    for opt in (0, 3):
        baseline_engine, baseline, baseline_correct4, baseline_scalar_correct = compile_probe(raw, opt)
        candidate_engine, trial, candidate_correct4, candidate_scalar_correct = compile_probe(candidate.decode("utf-8"), opt)
        for i in range(25000):
            for lane in range(4):
                lhs, rhs = rng.getrandbits(32), rng.getrandbits(32)
                if i % 5 == 0:
                    lhs &= 0x807fffff
                elif i % 5 == 1:
                    rhs &= 0x807fffff
                elif i % 5 == 2:
                    if lane % 2:
                        lhs &= 0x807fffff
                    else:
                        rhs &= 0x807fffff
                elif i % 5 == 3:
                    lhs = (lhs & 0x807fffff) | ((1 + lane) << 23)
                    rhs = (rhs & 0x807fffff) | (200 << 23)
                x[lane], y[lane] = lhs, rhs
            for kind in range(3):
                baseline(x, y, a, kind)
                trial(x, y, b, kind)
                assert list(a) == list(b), (opt, i, kind, list(x), list(y), list(a), list(b))
                count += 4
        for correction4, scalar_correction in (
                (baseline_correct4, baseline_scalar_correct),
                (candidate_correct4, candidate_scalar_correct)):
            ma = (ctypes.c_uint32 * 4)()
            mb = (ctypes.c_uint32 * 4)()
            full = (ctypes.c_uint64 * 4)()
            needs = (ctypes.c_uint32 * 4)()
            corrected = (ctypes.c_uint64 * 4)()
            for i in range(4096):
                for lane in range(4):
                    ma[lane] = (1 << 23) | rng.getrandbits(23)
                    mb[lane] = (1 << 23) | rng.getrandbits(23)
                    full[lane] = ma[lane] * mb[lane]
                    needs[lane] = (i >> lane) & 1
                correction4(ma, mb, full, needs, corrected)
                for lane in range(4):
                    expected = scalar_correction(ma[lane], mb[lane], full[lane]) \
                        if needs[lane] else full[lane]
                    assert corrected[lane] == expected, (
                        opt, i, lane, ma[lane], mb[lane], full[lane],
                        needs[lane], corrected[lane], expected)
                count += 4
        baseline_engine.close()
        candidate_engine.close()
    print(f"Exact vector discard: {count} lane tuples matched")


def run_packed_correction():
    raw = arithmetic()
    candidate, detail = packed_correction(raw)
    assert detail["cache"] is False
    # Exercise the EE adapter on the same arithmetic plus a specialized
    # guest FMAC call. The complete multiply differential runs below.
    suffix = """
declare i32 @ee_vu0_ir_fmac_s2_1_0_15_true(ptr, ptr, i32, i32, i32, i32)
define i32 @guest_fmac(ptr %cpu, ptr %rt) {
  %r = call i32 @ee_vu0_ir_fmac_s2_1_0_15_true(ptr %cpu, ptr %rt, i32 0, i32 4, i32 5, i32 6)
  ret i32 %r
}
"""
    try:
        packed_vu0(raw.encode("utf-8"))
    except ValueError:
        pass
    else:
        raise AssertionError("EE adapter admitted an unrelated module")
    ee_candidate, helpers = packed_vu0((raw + suffix).encode("utf-8"))
    assert ee_candidate.decode("utf-8") == candidate + suffix
    assert helpers == ["vu_mul4", "vu_mul_correction_delta4"]
    llvm.parse_assembly(ee_candidate.decode("utf-8")).verify()
    try:
        packed_correction(candidate)
    except ValueError:
        pass
    else:
        raise AssertionError("reapplying packed correction should be refused")
    # Exhaust every low-23-bit remainder with representative high bits.
    # The correction is permitted only below 2**15.
    for upper in (1 << 23, (1 << 24) - 1, 1 << 24, (1 << 25) - 1):
        for rem in range(1 << 15):
            full = (upper << 23) | rem
            assert (full - (1 << 15)) >> 23 == upper - 1
    lanes = ctypes.c_uint32 * 4
    results = ctypes.c_uint32 * 12
    x, y, a, b = lanes(), lanes(), results(), results()
    rng = random.Random(0x730)
    count = 0
    for opt in (0, 3):
        base_engine, base, _, _ = compile_probe(raw, opt)
        trial_engine, trial, _, _ = compile_probe(candidate, opt)
        for i in range(16000):
            for lane in range(4):
                if i < 12000:
                    # Odd significand is invertible mod 2**23. Construct
                    # products around both sides of the correction boundary.
                    ma = rng.randrange(1, 1 << 23, 2)
                    rem = (0, 1, 32767, 32768, 32769, 0x7fffff)[(i + lane) % 6]
                    mb = (pow(ma, -1, 1 << 23) * rem) & 0x7fffff
                    ea = (1, 127, 254, 255, 0)[(i + lane) % 5]
                    eb = (127, 1, 255, 254, 0)[(i // 5 + lane) % 5]
                    x[lane] = (rng.getrandbits(1) << 31) | (ea << 23) | ma
                    y[lane] = (rng.getrandbits(1) << 31) | (eb << 23) | mb
                else:
                    x[lane], y[lane] = rng.getrandbits(32), rng.getrandbits(32)
            base(x, y, a, 0)
            trial(x, y, b, 0)
            assert list(a) == list(b), (opt, i, list(x), list(y), list(a), list(b))
            count += 4
        base_engine.close()
        trial_engine.close()
    print(f"Packed Booth correction: {count} exact vector multiply lane tuples matched")


if __name__ == "__main__":
    run()
    run_packed_correction()
