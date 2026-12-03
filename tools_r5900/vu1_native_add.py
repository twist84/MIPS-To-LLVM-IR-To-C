#!/usr/bin/env python3
"""Native SIMD addition/subtraction for ordinary VU1 lanes with exact range fallback."""
from vu1_shortcut import TYPE, splat
import re

SIGNATURE = f"define internal {TYPE} @vu_add4(<4 x i32> %lhs, <4 x i32> %rhs, i1 %subtract) alwaysinline {{\n"
PROFILE = "@vu_add_shortcut_counts = internal global [3 x i64] zeroinitializer, align 8\n"


def bump(index):
    return (f"  %count_ptr_{index} = getelementptr inbounds [3 x i64], ptr @vu_add_shortcut_counts, i64 0, i64 {index}\n"
            f"  %count_old_{index} = atomicrmw add ptr %count_ptr_{index}, i64 1 monotonic\n")


def transform(ir, profile=False):
    if (ir.count(SIGNATURE) != 1 or "@vu_add4_exact(" in ir or
            "@ee_vu1_add_shortcut_profile(" in ir or "@vu_add_shortcut_counts" in ir):
        raise ValueError("expected one unmodified vector addition definition")
    start = ir.index(SIGNATURE)
    end = ir.index("\n}\n", start) + 3
    original = ir[start:end]
    if "@vu_clz26_4(" not in original or "%underflow" not in original:
        raise ValueError("unrecognized exact VU1 addition")
    exact = original.replace("@vu_add4(", "@vu_add4_exact(", 1)
    z = "zeroinitializer"
    # Both nonzero exponents in [25,253] ensure even the smallest
    # nonzero cancellation stays normal, and addition cannot overflow.
    # Explicitly normalize guest exponent-zero values to signed zero.
    # Ordinary rounding intentionally follows host arithmetic.
    wrapper = f"""{SIGNATURE}entry:
{bump(0) if profile else ''}  %ea0 = lshr <4 x i32> %lhs, {splat(23)}
  %eb0 = lshr <4 x i32> %rhs, {splat(23)}
  %ea = and <4 x i32> %ea0, {splat(255)}
  %eb = and <4 x i32> %eb0, {splat(255)}
  %az = icmp eq <4 x i32> %ea, {z}
  %bz = icmp eq <4 x i32> %eb, {z}
  %alow = icmp uge <4 x i32> %ea, {splat(25)}
  %blow = icmp uge <4 x i32> %eb, {splat(25)}
  %ahigh = icmp ule <4 x i32> %ea, {splat(253)}
  %bhigh = icmp ule <4 x i32> %eb, {splat(253)}
  %anormal = and <4 x i1> %alow, %ahigh
  %bnormal = and <4 x i1> %blow, %bhigh
  %asafe = or <4 x i1> %az, %anormal
  %bsafe = or <4 x i1> %bz, %bnormal
  %safe = and <4 x i1> %asafe, %bsafe
  %mask = bitcast <4 x i1> %safe to i4
  %all_safe = icmp eq i4 %mask, -1
  br i1 %all_safe, label %host, label %exact
host:
{bump(1) if profile else ''}  %subsign = select i1 %subtract, <4 x i32> {splat(-2147483648)}, <4 x i32> {z}
  %b = xor <4 x i32> %rhs, %subsign
  %asign = and <4 x i32> %lhs, {splat(-2147483648)}
  %bsign = and <4 x i32> %b, {splat(-2147483648)}
  %clean_a = select <4 x i1> %az, <4 x i32> %asign, <4 x i32> %lhs
  %clean_b = select <4 x i1> %bz, <4 x i32> %bsign, <4 x i32> %b
  %fa = bitcast <4 x i32> %clean_a to <4 x float>
  %fb = bitcast <4 x i32> %clean_b to <4 x float>
  %sum = fadd <4 x float> %fa, %fb
  %raw = bitcast <4 x float> %sum to <4 x i32>
  %mag = and <4 x i32> %raw, {splat(2147483647)}
  %is_zero = icmp eq <4 x i32> %mag, {z}
  %zero_sign = and <4 x i32> %asign, %bsign
  %bits = select <4 x i1> %is_zero, <4 x i32> %zero_sign, <4 x i32> %raw
  %out = insertvalue {TYPE} zeroinitializer, <4 x i32> %bits, 0
  ret {TYPE} %out
exact:
{bump(2) if profile else ''}  %fallback = call {TYPE} @vu_add4_exact(<4 x i32> %lhs, <4 x i32> %rhs, i1 %subtract)
  ret {TYPE} %fallback
}}
"""
    result = ir[:start] + (PROFILE if profile else "") + exact + "\n" + wrapper + ir[end:]
    if profile:
        linkage = "dso_local dllexport " if re.search(
            r"(?m)^define dso_local dllexport ptr @ee_vu1_aot_info\(", ir) else "dso_local "
        result += f"\ndefine {linkage}void @ee_vu1_add_shortcut_profile(ptr %out) nounwind {{\nentry:\n"
        for index in range(3):
            result += (f"  %p{index} = getelementptr inbounds [3 x i64], ptr @vu_add_shortcut_counts, i64 0, i64 {index}\n"
                       f"  %v{index} = load atomic i64, ptr %p{index} monotonic, align 8\n"
                       f"  %o{index} = getelementptr inbounds i64, ptr %out, i64 {index}\n"
                       f"  store i64 %v{index}, ptr %o{index}, align 8\n")
        result += "  ret void\n}\n"
    return result
