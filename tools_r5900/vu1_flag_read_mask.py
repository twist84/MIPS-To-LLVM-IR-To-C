"""Exact mask-based eight-slot VU history read on little-endian x86-64."""
import hashlib
import platform
import re
import sys

# Hash the canonical LF helper, after the same normalization as transform().
READ_SHA = "c0bce3029dc78e7880f3cef12b9d5dea843d727f573bc9eaa18e4d1c32d1ac16"
READ = """define internal i32 @vu_flag_read(ptr %head, ptr %times, ptr %values,
    i32 %now) alwaysinline {
entry:
  %h = load i32, ptr %head, align 4
  %base = and i32 %h, 7
  %ts = load <8 x i32>, ptr %times, align 4
  %ready = add <8 x i32> %ts, <i32 4, i32 4, i32 4, i32 4, i32 4, i32 4, i32 4, i32 4>
  %now0 = insertelement <8 x i32> poison, i32 %now, i32 0
  %now8 = shufflevector <8 x i32> %now0, <8 x i32> poison, <8 x i32> zeroinitializer
  %visible = icmp ule <8 x i32> %ready, %now8
  %bits = bitcast <8 x i1> %visible to i8
  %mask = zext i8 %bits to i32
  %upper = shl i32 %mask, 8
  %double = or i32 %mask, %upper
  %shifted = lshr i32 %double, %base
  %ordered = and i32 %shifted, 255
  %fallback = or i32 %ordered, 1
  %leading = call i32 @llvm.ctlz.i32(i32 %fallback, i1 false)
  %rank = sub i32 31, %leading
  %slot = add i32 %base, %rank
  %index = and i32 %slot, 7
  %vp = getelementptr i32, ptr %values, i32 %index
  %value = load i32, ptr %vp, align 4
  ret i32 %value
}"""


def select_slot(head, mask):
    """Oldest slot is head & 7, newest is (head - 1) & 7."""
    base = head & 7
    ordered = ((mask | (mask << 8)) >> base) & 255
    return (base + (ordered | 1).bit_length() - 1) & 7


def transform(source):
    source = source.replace("\r\n", "\n")
    if sys.byteorder != "little" or platform.machine().lower() not in ("x86_64", "amd64"):
        raise ValueError("mask read requires little-endian x86-64")
    # Current generated IR has no explicit target. Reject an unexpected
    # layout/triple rather than interpreting a vector mask with another ABI.
    if re.search(r"(?m)^target (?:datalayout|triple)\s*=", source):
        raise ValueError("unexpected explicit target in lifted IR")
    matches = list(re.finditer(r"define internal i32 @vu_flag_read\(.*?\n}", source, re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0].group().encode()).hexdigest() != READ_SHA:
        raise ValueError("flag history read helper semantics changed")
    if source.count("declare i32 @llvm.ctlz.i32(i32, i1 immarg)") != 1:
        raise ValueError("unexpected ctlz intrinsic declaration")
    match = matches[0]
    return source[:match.start()] + READ + source[match.end():], {
        "read_sites": source.count("call i32 @vu_flag_read("),
        "original_helper_sha256": READ_SHA,
        "replacement_helper_sha256": hashlib.sha256(READ.encode()).hexdigest(),
    }
