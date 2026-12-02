"""Exact, isolated packed-significand Booth correction candidate (not a cache)."""

_SIGNATURE = ("define internal <4 x i64> @vu_mul_correct4(<4 x i32> %ma, "
              "<4 x i32> %mb, <4 x i64> %full, <4 x i1> %needs) noinline {")
_DELTA = ("define internal <4 x i32> @vu_mul_correction_delta4(<4 x i32> %ma, "
          "<4 x i32> %mb, <4 x i32> %full_low, <4 x i1> %needs) noinline {")
_TAIL = """  %lost64 = zext <4 x i32> %lost to <4 x i64>
  %product = sub <4 x i64> %full, %lost64
  %result = select <4 x i1> %needs, <4 x i64> %product, <4 x i64> %full
  ret <4 x i64> %result"""
_NEW_TAIL = """  %decrement = lshr <4 x i32> %lost, <i32 15, i32 15, i32 15, i32 15>
  %delta = select <4 x i1> %needs, <4 x i32> %decrement, <4 x i32> zeroinitializer
  ret <4 x i32> %delta"""
_CALL = """  br i1 %any, label %correct, label %normalize
correct:
  %corrected = call <4 x i64> @vu_mul_correct4(<4 x i32> %ma, <4 x i32> %mb, <4 x i64> %full, <4 x i1> %needs)
  br label %normalize
normalize:
  %product = phi <4 x i64> [ %full, %entry ], [ %corrected, %correct ]
  %shifted = lshr <4 x i64> %product, <i64 23, i64 23, i64 23, i64 23>
  %sig = trunc <4 x i64> %shifted to <4 x i32>"""
_NEW_CALL = """  %shifted = lshr <4 x i64> %full, <i64 23, i64 23, i64 23, i64 23>
  %full_sig = trunc <4 x i64> %shifted to <4 x i32>
  br i1 %any, label %correct, label %normalize
correct:
  %delta = call <4 x i32> @vu_mul_correction_delta4(<4 x i32> %ma, <4 x i32> %mb, <4 x i32> %full_low, <4 x i1> %needs)
  %corrected_sig = sub <4 x i32> %full_sig, %delta
  br label %normalize
normalize:
  %sig = phi <4 x i32> [ %full_sig, %entry ], [ %corrected_sig, %correct ]"""
_GUARD = """  %boundary_bits = and <4 x i32> %full_low, <i32 8355840, i32 8355840, i32 8355840, i32 8355840>
  %boundary = icmp eq <4 x i32> %boundary_bits, zeroinitializer
  %nonzero = xor <4 x i1> %zero, <i1 true, i1 true, i1 true, i1 true>
  %needs = and <4 x i1> %boundary, %nonzero"""


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError("unexpected exact packed-correction IR anchor")
    return text.replace(old, new, 1)


def packed_correction(ir):
    # For an eligible lane full mod 2**23 < 2**15. Subtracting the
    # original Booth correction (0 or 2**15) therefore changes
    # full >> 23 by precisely 0 or 1. Ineligible lanes have delta 0.
    # The 24x24-bit product cannot underflow the full integer.
    # Keep the original full-product helper for independent probes.
    # Do not combine this isolated candidate with any cache/probe rewrite.
    if any(marker in ir for marker in ("@vu_mul_correction_delta4", "@p5t_", "@p5s_",
                                       "@p5u_", "@ee_vu1_mul_profile_")):
        raise ValueError("already transformed or instrumented IR")
    if any(ir.count(anchor) != 1 for anchor in (_SIGNATURE, _GUARD, _CALL)):
        raise ValueError("unsupported original vector multiply")
    start = ir.index(_SIGNATURE)
    end = ir.index("\n}", start) + 2
    original = ir[start:end]
    narrow = once(original, _SIGNATURE, _DELTA)
    narrow = once(narrow, "  %full_low = trunc <4 x i64> %full to <4 x i32>\n", "")
    narrow = once(narrow, _TAIL, _NEW_TAIL)
    ir = ir[:end] + "\n\n" + narrow + ir[end:]
    ir = once(ir, _CALL, _NEW_CALL)
    return ir, {"experiment": "packed Booth significand correction",
                "helper": "vu_mul_correction_delta4",
                "cache": False, "wide_product_phi_removed": True,
                "preserved_outputs": ["result_bits", "overflow", "underflow"]}
