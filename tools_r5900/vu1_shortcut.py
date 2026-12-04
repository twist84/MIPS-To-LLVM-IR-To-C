#!/usr/bin/env python3
"""Opt-in post-lift native SIMD multiply; preserve the original exact range path."""
import re

TYPE = "{ <4 x i32>, <4 x i1>, <4 x i1> }"
SIGNATURE = f"define internal {TYPE} @vu_mul4(<4 x i32> %lhs, <4 x i32> %rhs) alwaysinline {{\n"
PROFILE_GLOBAL = "@vu_shortcut_counts = internal global [3 x i64] zeroinitializer, align 8\n"


def splat(value):
    return "<" + ", ".join(f"i32 {value}" for _ in range(4)) + ">"


def bump(index):
    return (f"  %count_ptr_{index} = getelementptr inbounds [3 x i64], ptr @vu_shortcut_counts, i64 0, i64 {index}\n"
            f"  %count_old_{index} = atomicrmw add ptr %count_ptr_{index}, i64 1 monotonic\n")


def transform(ir, profile=False):
    """Replace only the vector multiply entry, leaving the exact helper and all ABI/state code intact.

    Ordinary binary32 normals with a conservative product exponent are eligible;
    zero/denormal operands produce signed zero per guest semantics. Any other
    nonzero lane forces the original vector path. Native rounding is deliberately
    approximate; no fast-math or FMA contraction flags are used.
    """
    if (ir.count(SIGNATURE) != 1 or "@vu_mul4_exact(" in ir or
            "@ee_vu1_shortcut_profile(" in ir or "@vu_shortcut_counts" in ir):
        raise ValueError("expected one unmodified vector FMAC multiply definition")
    start = ir.index(SIGNATURE)
    end = ir.index("\n}\n", start) + 3
    original = ir[start:end]
    if "@vu_mul_correct4(" not in original or "normalize:" not in original:
        raise ValueError("unrecognized exact VU1 multiply implementation")
    exact = original.replace("@vu_mul4(", "@vu_mul4_exact(", 1)
    zero = "zeroinitializer"
    wrapper = f"""{SIGNATURE}entry:
{bump(0) if profile else ''}  %ea_shift = lshr <4 x i32> %lhs, {splat(23)}
  %eb_shift = lshr <4 x i32> %rhs, {splat(23)}
  %ea = and <4 x i32> %ea_shift, {splat(255)}
  %eb = and <4 x i32> %eb_shift, {splat(255)}
  %a_zero = icmp eq <4 x i32> %ea, {zero}
  %b_zero = icmp eq <4 x i32> %eb, {zero}
  %is_zero = or <4 x i1> %a_zero, %b_zero
  %a_special = icmp eq <4 x i32> %ea, {splat(255)}
  %b_special = icmp eq <4 x i32> %eb, {splat(255)}
  %special = or <4 x i1> %a_special, %b_special
  %normal = xor <4 x i1> %special, <i1 true, i1 true, i1 true, i1 true>
  %sum_exp = add <4 x i32> %ea, %eb
  %biased = sub <4 x i32> %sum_exp, {splat(127)}
  %safe_low = icmp sge <4 x i32> %biased, {splat(2)}
  %safe_high = icmp sle <4 x i32> %biased, {splat(253)}
  %safe_range = and <4 x i1> %safe_low, %safe_high
  %ordinary = and <4 x i1> %normal, %safe_range
  %safe = or <4 x i1> %is_zero, %ordinary
  %mask = bitcast <4 x i1> %safe to i4
  %all_safe = icmp eq i4 %mask, -1
  br i1 %all_safe, label %host, label %exact
host:
{bump(1) if profile else ''}  %clean_a = select <4 x i1> %is_zero, <4 x i32> {zero}, <4 x i32> %lhs
  %clean_b = select <4 x i1> %is_zero, <4 x i32> {zero}, <4 x i32> %rhs
  %float_a = bitcast <4 x i32> %clean_a to <4 x float>
  %float_b = bitcast <4 x i32> %clean_b to <4 x float>
  %product = fmul <4 x float> %float_a, %float_b
  %product_bits = bitcast <4 x float> %product to <4 x i32>
  %sign_xor = xor <4 x i32> %lhs, %rhs
  %sign = and <4 x i32> %sign_xor, {splat(-2147483648)}
  %bits = select <4 x i1> %is_zero, <4 x i32> %sign, <4 x i32> %product_bits
  %out = insertvalue {TYPE} zeroinitializer, <4 x i32> %bits, 0
  ret {TYPE} %out
exact:
{bump(2) if profile else ''}  %fallback = call {TYPE} @vu_mul4_exact(<4 x i32> %lhs, <4 x i32> %rhs)
  ret {TYPE} %fallback
}}
"""
    # Keep the original function body byte-for-byte apart from its name.
    result = ir[:start] + (PROFILE_GLOBAL if profile else "") + exact + "\n" + wrapper + ir[end:]
    if profile:
        linkage = "dso_local dllexport " if re.search(
            r"(?m)^define dso_local dllexport ptr @ee_vu1_aot_info\(", ir) else "dso_local "
        result += f"\ndefine {linkage}void @ee_vu1_shortcut_profile(ptr %out) nounwind {{\nentry:\n"
        for index in range(3):
            result += (f"  %p{index} = getelementptr inbounds [3 x i64], ptr @vu_shortcut_counts, i64 0, i64 {index}\n"
                       f"  %v{index} = load atomic i64, ptr %p{index} monotonic, align 8\n"
                       f"  %o{index} = getelementptr inbounds i64, ptr %out, i64 {index}\n"
                       f"  store i64 %v{index}, ptr %o{index}, align 8\n")
        result += "  ret void\n}\n"
    return result
