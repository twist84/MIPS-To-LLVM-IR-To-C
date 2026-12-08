"""Exercise real IR parsing, C compilation, execution, and fail-closed output."""
import ctypes
from pathlib import Path
import subprocess
import sys
import tempfile

CONVERTER, CLANG, IOP_FIXTURE = sys.argv[1:]

IR = """
declare {i32, i1} @llvm.sadd.with.overflow.i32(i32, i32)
declare {i32, i1} @llvm.ssub.with.overflow.i32(i32, i32)
define i32 @guest_scalar(i32 %a, i32 %b) {
entry:
  %shift = and i32 %b, 31
  %signed = icmp slt i32 %a, %b
  %right = ashr i32 %a, %shift
  %left = shl i32 %a, %shift
  %mul = mul i32 %left, %b
  %sum = add i32 %mul, %right
  %chosen = select i1 %signed, i32 %sum, i32 %a
  %short = trunc i32 %chosen to i16
  %ext = sext i16 %short to i32
  %bit = trunc i32 %b to i1
  %inv = xor i1 %bit, true
  %mask = sext i1 %inv to i32
  %result = xor i32 %ext, %mask
  ret i32 %result
}
define i32 @guest_loop(i32 %a, i32 %b, i32 %count) {
entry:
  br label %loop
loop:
  %x = phi i32 [ %a, %entry ], [ %y, %body ]
  %y = phi i32 [ %b, %entry ], [ %x, %body ]
  %n = phi i32 [ %count, %entry ], [ %dec, %body ]
  switch i32 %n, label %body [ i32 0, label %done ]
body:
  %dec = sub i32 %n, 1
  br label %loop
done:
  %r = sub i32 %x, %y
  ret i32 %r
}
define i64 @guest_wide(i64 %a, i64 %b) {
entry:
  %n = and i64 %b, 63
  %s = ashr i64 %a, %n
  %m = mul i64 %a, %b
  %c = icmp sge i64 %a, %b
  %r = select i1 %c, i64 %m, i64 %s
  ret i64 %r
}
define i32 @guest_memory(ptr %buffer, i32 %input, i32 %index) {
entry:
  %slot = alloca ptr, align 8
  %scratch = alloca i32, i32 3, align 16
  %unaligned = getelementptr i8, ptr %buffer, i64 1
  store ptr %unaligned, ptr %slot
  %p = load ptr, ptr %slot
  store i32 %input, ptr %p, align 1
  %last = getelementptr i32, ptr %scratch, i64 2
  store i32 305419896, ptr %last
  %middle = getelementptr i32, ptr %last, i32 -1
  store i32 %input, ptr %middle
  %v = load i32, ptr %middle
  %last_v = load i32, ptr %last
  %use_null = icmp eq i32 %index, 0
  %choice = select i1 %use_null, ptr null, ptr %p
  %is_null = icmp eq ptr %choice, null
  br i1 %is_null, label %zero, label %nonzero
zero:
  br label %join
nonzero:
  %shift = and i32 %index, 3
  %other = getelementptr i8, ptr %buffer, i32 %shift
  br label %join
join:
  %result_ptr = phi ptr [ %p, %zero ], [ %other, %nonzero ]
  %byte = load i8, ptr %result_ptr, align 1
  %byte32 = zext i8 %byte to i32
  %half = trunc i32 %v to i16
  store i16 %half, ptr %buffer, align 1
  %half_read = load i16, ptr %buffer, align 1
  %wide_half = zext i16 %half_read to i32
  %sum = xor i32 %v, %last_v
  %mix = xor i32 %sum, %wide_half
  %result = add i32 %mix, %byte32
  ret i32 %result
}
declare i32 @host_callback(ptr, i32)
define i32 @guest_bool_callback(ptr %fn, ptr %state, i32 %v) {
entry:
  %small = trunc i32 %v to i16
  %flag = trunc i32 %v to i1
  %ok = call i1 %fn(ptr %state, i16 zeroext %small, i1 zeroext %flag)
  %r = zext i1 %ok to i32
  ret i32 %r
}
declare i8 @host_read8(i32)
declare void @host_write16(ptr, i16)
declare float @unused_fp(float)
define i32 @guest_aggregate(ptr %buffer, i32 %index, i32 %input) {
entry:
  %field = getelementptr {i8, [3 x i32], i64}, ptr %buffer, i32 0, i32 1, i32 %index
  store i32 %input, ptr %field, align 1
  %last = getelementptr {i8, [3 x i32], i64}, ptr %buffer, i32 0, i32 2
  %word = load i64, ptr %last, align 1
  %byte = call i8 @host_read8(i32 %input)
  %small = trunc i64 %word to i16
  call void @host_write16(ptr %buffer, i16 %small)
  %v = zext i8 %byte to i32
  %r = xor i32 %v, %input
  ret i32 %r
}
define i32 @guest_calls(ptr %context, ptr %fn, i32 %input) {
entry:
  %narrow = trunc i32 %input to i8
  %internal = call i8 @narrow_helper(i8 %narrow)
  %a = zext i8 %internal to i32
  %b = call i32 @host_callback(ptr %context, i32 %a)
  %r = call i32 %fn(ptr %context, i32 %b)
  ret i32 %r
}
define internal i8 @narrow_helper(i8 %input) {
entry:
  %r = add i8 %input, 17
  ret i8 %r
}
%pair = type { i32, [2 x i16], i1 }
define internal %pair @make_pair(i32 %a, i32 %b) {
entry:
  %low = trunc i32 %b to i16
  %flag = trunc i32 %a to i1
  %x = insertvalue %pair poison, i32 %a, 0
  %y = insertvalue %pair %x, i16 %low, 1, 0
  %z = insertvalue %pair %y, i16 1234, 1, 1
  %r = insertvalue %pair %z, i1 %flag, 2
  ret %pair %r
}
define internal i32 @read_pair(%pair %p) {
entry:
  %x = extractvalue %pair %p, 0
  %array = extractvalue %pair %p, 1
  %lo = extractvalue [2 x i16] %array, 0
  %hi = extractvalue %pair %p, 1, 1
  %flag = extractvalue %pair %p, 2
  %l = zext i16 %lo to i32
  %h = zext i16 %hi to i32
  %f = zext i1 %flag to i32
  %a = add i32 %x, %l
  %b = xor i32 %a, %h
  %r = add i32 %b, %f
  ret i32 %r
}
define i32 @guest_ssa(i32 %a, i32 %b, i32 %count) {
entry:
  %p = call %pair @make_pair(i32 %a, i32 %b)
  %flag = trunc i32 %b to i1
  %choice = select i1 %flag, %pair %p, %pair {i32 17, [2 x i16] [i16 8, i16 -1], i1 true}
  br label %loop
loop:
  %x = phi %pair [ %choice, %entry ], [ %y, %body ]
  %y = phi %pair [ zeroinitializer, %entry ], [ %x, %body ]
  %n = phi i32 [ %count, %entry ], [ %dec, %body ]
  %done = icmp eq i32 %n, 0
  br i1 %done, label %exit, label %body
body:
  %dec = sub i32 %n, 1
  br label %loop
exit:
  %r = call i32 @read_pair(%pair %x)
  %s = call i32 @read_pair(%pair %y)
  %result = sub i32 %r, %s
  ret i32 %result
}
define i64 @guest_division(i64 %a, i64 %b, ptr %out) {
entry:
  %zero = icmp eq i64 %b, 0
  %min = icmp eq i64 %a, -9223372036854775808
  %minus_one = icmp eq i64 %b, -1
  %overflow = and i1 %min, %minus_one
  %invalid = or i1 %zero, %overflow
  br i1 %invalid, label %guard, label %normal
guard:
  store i64 %a, ptr %out, align 1
  ret i64 0
normal:
  %q = sdiv i64 %a, %b
  %r = srem i64 %a, %b
  %uq = udiv i64 %a, %b
  %ur = urem i64 %a, %b
  %mix = xor i64 %q, %uq
  %rmix = xor i64 %r, %ur
  store i64 %rmix, ptr %out, align 1
  ret i64 %mix
}
"""

DRIVER = r"""
#include <stdint.h>
#include <stdbool.h>
#include <inttypes.h>
#include <stdio.h>
uint32_t guest_scalar(uint32_t, uint32_t);
uint32_t guest_ssa(uint32_t, uint32_t, uint32_t);
uint32_t guest_loop(uint32_t, uint32_t, uint32_t);
uint64_t guest_wide(uint64_t, uint64_t);
uint32_t guest_memory(void *, uint32_t, uint32_t);
typedef uint32_t (*callback)(void *, uint32_t);
uint32_t guest_calls(void *, callback, uint32_t);
uint64_t guest_division(uint64_t, uint64_t, void *);
uint32_t guest_aggregate(void *, uint32_t, uint32_t);
uint32_t guest_bool_callback(void *, void *, uint32_t);
static bool bool_callback(void *state, uint16_t value, bool flag)
{
    uint32_t *word = state;
    *word ^= (uint32_t)value | ((uint32_t)flag << 16);
    return ((*word >> 2) & 1u) != 0u;
}
uint8_t host_read8(uint32_t v)
{
    return (uint8_t)(v ^ 0xa5u);
}
void host_write16(void *p, uint16_t v)
{
    unsigned char *bytes = p;
    bytes[0] = (unsigned char)v;
    bytes[1] = (unsigned char)(v >> 8);
}

uint32_t host_callback(void *context, uint32_t input)
{
    uint32_t *state = context;
    *state += input;
    return *state;
}

static uint32_t indirect_callback(void *context, uint32_t input)
{
    uint32_t *state = context;
    *state ^= input + 3u;
    return *state;
}

int main(void)
{
    const uint32_t a[] = {0, 1, 31, 32, 65535, 0x80000000u, 0xffffffffu};
    for (unsigned i = 0; i < sizeof(a)/sizeof(a[0]); ++i)
        for (unsigned j = 0; j < sizeof(a)/sizeof(a[0]); ++j)
        {
            printf("%08" PRIx32 "\n", guest_scalar(a[i], a[j]));
            printf("%08" PRIx32 "\n", guest_ssa(a[i], a[j], j));
            printf("%08" PRIx32 "\n", guest_loop(a[i], a[j], j));
            printf("%016" PRIx64 "\n",
                guest_wide(((uint64_t)a[i] << 32) | a[j], a[j]));
            unsigned char buffer[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
            uint32_t result = guest_memory(buffer, a[i], a[j]);
            printf("%08" PRIx32 " ", result);
            for (unsigned k = 0; k < sizeof(buffer); ++k)
                printf("%02x", (unsigned)buffer[k]);
            puts("");
            unsigned char aggregate[24] = {0};
            aggregate[16] = 0x78;
            aggregate[17] = 0x56;
            uint32_t agg = guest_aggregate(aggregate, j % 3u, a[i]);
            printf("%08" PRIx32 " ", agg);
            for (unsigned k = 0; k < sizeof(aggregate); ++k)
            {
                printf("%02x", (unsigned)aggregate[k]);
            }
            puts("");
            uint32_t bool_state = a[j];
            uint32_t bool_result = guest_bool_callback((void *)bool_callback, &bool_state, a[i]);
            printf("%08" PRIx32 " %08" PRIx32 "\n", bool_result, bool_state);
            uint32_t state = a[j];
            uint32_t calls = guest_calls(&state, indirect_callback, a[i]);
            printf("%08" PRIx32 " %08" PRIx32 "\n", calls, state);
        }
    const uint64_t divs[] = {0, 1, 2, 7, UINT64_MAX, UINT64_MAX - 1,
                            UINT64_C(0x8000000000000000), UINT64_C(0x7fffffffffffffff)};
    for (unsigned i = 0; i < sizeof(divs)/sizeof(divs[0]); ++i)
        for (unsigned j = 0; j < sizeof(divs)/sizeof(divs[0]); ++j)
        {
            uint64_t rem = 0;
            uint64_t quot = guest_division(divs[i], divs[j], &rem);
            printf("%016" PRIx64 " %016" PRIx64 "\n", quot, rem);
        }
    return 0;
}
"""


def run(*args):
    if sys.platform == "win32" and args[0] == CLANG and "-c" not in args:
        # MSVC's CRT does not supply LLVM's wide-integer helpers (for
        # example __floatuntisf). Link the matching Clang compiler-rt
        # builtins for both original IR and generated C, including DLLs.
        args = (args[0], "--rtlib=compiler-rt", *args[1:])
    result = subprocess.run(args, capture_output=True)
    if result.returncode != 0:
        print(result.stdout.decode(errors="replace"), file=sys.stderr)
        print(result.stderr.decode(errors="replace"), file=sys.stderr)
        result.check_returncode()
    return result


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    ir = root / "fixture.ll"
    source = root / "fixture.c"
    driver = root / "driver.c"
    ir.write_text(IR, encoding="utf-8")
    driver.write_text(DRIVER, encoding="utf-8")
    run(CONVERTER, str(ir), str(source))
    first = source.read_bytes()
    # Fixed prelude fingerprint from the pre-decomposition emitter.
    # Generated files are written in binary mode on both platforms.
    prelude = first[:5699]
    fingerprint = 0xcbf29ce484222325
    for byte in prelude:
        fingerprint = ((fingerprint ^ byte) * 0x100000001b3) & 0xffffffffffffffff
    assert len(prelude) == 5699 and fingerprint == 0x04ca00a08076e1f7
    assert b"bool llvm_to_c_v" in first and b"_Bool" not in first
    assert b"static_assert(" in first and b"alignas(" in first
    run(CONVERTER, str(ir), str(source))
    assert source.read_bytes() == first
    suffix = ".exe" if sys.platform == "win32" else ""
    reference = root / ("reference" + suffix)
    run(CLANG, "-std=c23", "-O2", str(ir), str(driver), "-o", str(reference))
    expected = run(str(reference)).stdout
    for opt in ("-O0", "-O2"):
        generated = root / ("generated" + suffix)
        run(CLANG, "-std=c23", opt, str(source), str(driver), "-o", str(generated))
        actual = run(str(generated)).stdout
        if actual != expected:
            want, got = expected.splitlines(), actual.splitlines()
            line = next((i for i, (x, y) in enumerate(zip(want, got)) if x != y),
                        min(len(want), len(got)))
            raise AssertionError(f"{opt}: line {line + 1}; "
                                 f"expected {want[line:line+1]}, got {got[line:line+1]}")

    # Hidden external functions remain linkable across translation units but
    # must not appear in the ELF dynamic symbol table.
    if sys.platform.startswith("linux"):
        visibility_inputs = (
            "define dso_local hidden i32 @hidden_entry(i32 %a) { "
            "%r = add i32 %a, 7 ret i32 %r }\n",
            "declare hidden i32 @hidden_entry(i32)\n"
            "define i32 @public_entry(i32 %a) { "
            "%r = call i32 @hidden_entry(i32 %a) ret i32 %r }\n",
        )
        visibility_ir = []
        visibility_c = []
        for index, content in enumerate(visibility_inputs):
            module = root / f"visibility_{index}.ll"
            translated = root / f"visibility_{index}.c"
            module.write_text(content, encoding="utf-8")
            run(CONVERTER, str(module), str(translated))
            assert b"LLVM_TO_C_HIDDEN uint32_t hidden_entry(" in translated.read_bytes()
            visibility_ir.append(str(module))
            visibility_c.append(str(translated))
        for name, inputs in (("native", visibility_ir), ("c23", visibility_c)):
            library = root / f"visibility-{name}.so"
            run(CLANG, "-std=c23", "-O2", "-shared", "-fPIC", *inputs, "-o", str(library))
            loaded = ctypes.CDLL(str(library))
            assert not hasattr(loaded, "hidden_entry"), name
            entry = loaded.public_entry
            entry.argtypes = [ctypes.c_uint32]
            entry.restype = ctypes.c_uint32
            for value in (0, 1, 0x80000000, 0xffffffff):
                assert entry(value) == (value + 7) & 0xffffffff, name
        print("Hidden function linkage and ELF visibility: PASS")

    # Reject unsupported instructions and malformed IR without replacing output.
    for unsupported in (
        "define protected i32 @f() { ret i32 0 }",
        "define i32 @f(ptr %p) { %v = load volatile i32, ptr %p ret i32 %v }",
        "define i32 @f(ptr %p) { %v = load atomic i32, ptr %p seq_cst, align 4 ret i32 %v }",
        "define i32 @f(ptr addrspace(1) %p) { %v = load i32, ptr addrspace(1) %p ret i32 %v }",
        "define ptr @f(i32 %n) { %v = alloca i32, i32 %n ret ptr %v }",
        "define ptr @f(ptr %p) { %v = getelementptr <{ i8, i32 }>, ptr %p, i32 0, i32 1 ret ptr %v }",
        'target datalayout = "E-p:64:64"\ndefine i32 @f() { ret i32 0 }',
        "declare i32 @variadic(i32, ...)\ndefine i32 @f() { %v = call i32 (i32, ...) @variadic(i32 0) ret i32 %v }",
        "define i32 @f(ptr %fn) { %v = call i8 %fn(i32 0) [ \"unsupported\"() ] %r = zext i8 %v to i32 ret i32 %r }",
        "define void @f(ptr %fn, i1 %b) { call void %fn(i1 %b) ret void }",
        "define void @f(ptr %fn, i32 %a) { %b = trunc i32 %a to i1 call void %fn(i1 %b) ret void }",
        "declare i32 @llvm.ctpop.i32(i32)\ndefine i32 @f(i32 %a) { %v = call i32 @llvm.ctpop.i32(i32 %a) ret i32 %v }",
        "@g = internal global i32 1\ndefine ptr @f() { ret ptr @g }",
        "@g = private constant <{ i8, i32 }> <{ i8 0, i32 1 }>\ndefine ptr @f() { ret ptr @g }",
        "@g = private constant i32 poison\ndefine ptr @f() { ret ptr @g }",
        "define i128 @f(i128 %a) { ret i128 %a }",
        "define i32 @f() { ret i32 poison }",
        "define float @f(float %a) { ret float %a }",
        "define i32 @f(ptr %p, i32 %a) { %v = bitcast i32 %a to float %r = call i32 %p(float %v) ret i32 %r }",
        "define i32 @f(i32 %a) { %v = bitcast i32 %a to float %r = fadd float %v, %v %b = bitcast float %r to i32 ret i32 %b }",
        "define i32 @f(ptr %p) { %v = load <4 x i1>, ptr %p %b = extractelement <4 x i1> %v, i32 0 %r = zext i1 %b to i32 ret i32 %r }",
        "define i32 @f(ptr %p) { %v = load <2 x i32>, ptr %p %r = extractelement <2 x i32> %v, i32 0 ret i32 %r }",
        "define {i32, i1} @f() { ret {i32, i1} zeroinitializer }",
        "define i32 @f(ptr %p) { %v = load {i32, i1}, ptr %p %r = extractvalue {i32, i1} %v, 0 ret i32 %r }",
        "define void @f(ptr %p) { store [2 x ptr] zeroinitializer, ptr %p ret void }",
        "define void @f(ptr %p) { store [2 x i1] zeroinitializer, ptr %p ret void }",
        "define void @f(ptr %p) { store [2 x i32] [i32 1, i32 2], ptr %p ret void }",
        "define i32 @f(ptr %p) { %v = call {i32, i1} %p() %r = extractvalue {i32, i1} %v, 0 ret i32 %r }",
        "define i32 @f() { %v = extractvalue {i32, i1} poison, 0 ret i32 %v }",
        "define internal {i32, i1} @g() { ret {i32, i1} zeroinitializer }\ndefine ptr @f() { ret ptr @g }",
        "not LLVM IR",
    ):
        ir.write_text(unsupported, encoding="utf-8")
        result = subprocess.run([CONVERTER, str(ir), str(source)], capture_output=True)
        assert result.returncode != 0 and result.stderr, unsupported
        assert source.read_bytes() == first

    # Exhaust every bit position and both zero contracts for all supported
    # scalar widths. Keep i128 internal to avoid a public wide integer ABI.
    ctlz_ir = root / "ctlz.ll"
    ctlz_c = root / "ctlz.c"
    ctlz_driver = root / "ctlz_driver.c"
    declarations = []
    definitions = []
    prototypes = []
    checks = []
    for bits in (1, 8, 16, 32, 64, 128):
        declarations.append(f"declare i{bits} @llvm.ctlz.i{bits}(i{bits}, i1 immarg)")
        for poison in ("false", "true"):
            name = f"count_{bits}_{poison}"
            definitions.append(f"""define i32 @{name}(i32 %position, i32 %zero) {{
entry:
  %shift = and i32 %position, {bits - 1}
  %is_zero = icmp ne i32 %zero, 0
  %amount = {"trunc" if bits < 32 else "zext"} i32 %shift to i{bits}
  %bit = shl i{bits} 1, %amount
  %input = select i1 %is_zero, i{bits} 0, i{bits} %bit
  %count = call i{bits} @llvm.ctlz.i{bits}(i{bits} %input, i1 {poison})
  %result = {"zext" if bits < 32 else "trunc"} i{bits} %count to i32
  ret i32 %result
}}""" if bits != 32 else f"""define i32 @{name}(i32 %position, i32 %zero) {{
entry:
  %shift = and i32 %position, 31
  %is_zero = icmp ne i32 %zero, 0
  %bit = shl i32 1, %shift
  %input = select i1 %is_zero, i32 0, i32 %bit
  %count = call i32 @llvm.ctlz.i32(i32 %input, i1 {poison})
  ret i32 %count
}}""")
            prototypes.append(f"unsigned {name}(unsigned, unsigned);")
            checks.append(f"for (unsigned p = 0; p < {bits}; ++p) "
                          f"if ({name}(p, 0) != {bits} - 1 - p) return 1;")
            if poison == "false":
                checks.append(f"if ({name}(0, 1) != {bits}) return 2;")
    ctlz_ir.write_text("\n".join(declarations + definitions))
    ctlz_driver.write_text("\n".join(prototypes + ["int main(void) {"] + checks + ["return 0; }"]))
    run(CONVERTER, str(ctlz_ir), str(ctlz_c))
    for opt in ("-O0", "-O2"):
        for implementation in (ctlz_ir, ctlz_c):
            executable = root / ("ctlz-test" + suffix)
            run(CLANG, "-std=c23", opt, str(implementation), str(ctlz_driver), "-o", str(executable))
            run(str(executable))
    print("Scalar ctlz: every bit position and defined zero case PASS")

    # Exercise the production 128-bit lane shapes, bitcasts and signed
    # min/max using an unaligned host buffer and an independent native baseline.
    vector_ir = root / "vector.ll"
    vector_c = root / "vector.c"
    vector_driver = root / "vector_driver.c"
    vector_ir.write_text("""
declare <4 x i32> @llvm.smax.v4i32(<4 x i32>, <4 x i32>)
declare <8 x i16> @llvm.smin.v8i16(<8 x i16>, <8 x i16>)
declare <16 x i8> @llvm.sadd.sat.v16i8(<16 x i8>, <16 x i8>)
declare <16 x i8> @llvm.ssub.sat.v16i8(<16 x i8>, <16 x i8>)
declare <2 x i64> @llvm.uadd.sat.v2i64(<2 x i64>, <2 x i64>)
declare <2 x i64> @llvm.usub.sat.v2i64(<2 x i64>, <2 x i64>)
define i64 @vector_test(ptr %p, i32 %index, i64 %input) {
entry:
  %v = load <2 x i64>, ptr %p, align 1
  %i = and i32 %index, 1
  %insert = insertelement <2 x i64> %v, i64 %input, i32 %i
  %bytes = bitcast <2 x i64> %insert to <16 x i8>
  %mixed = xor <16 x i8> %bytes, <i8 1, i8 2, i8 3, i8 4, i8 5, i8 6, i8 7, i8 8, i8 9, i8 10, i8 11, i8 12, i8 13, i8 14, i8 15, i8 16>
  %positive = call <16 x i8> @llvm.sadd.sat.v16i8(<16 x i8> %mixed, <16 x i8> %bytes)
  %negative = call <16 x i8> @llvm.ssub.sat.v16i8(<16 x i8> %mixed, <16 x i8> %bytes)
  %cmp = icmp slt <16 x i8> %mixed, %bytes
  %selected = select <16 x i1> %cmp, <16 x i8> %positive, <16 x i8> %negative
  %mask_bytes = sext <16 x i1> %cmp to <16 x i8>
  %masked = xor <16 x i8> %selected, %mask_bytes
  %shuffled = shufflevector <16 x i8> %masked, <16 x i8> %bytes, <16 x i32> <i32 15, i32 16, i32 14, i32 17, i32 13, i32 18, i32 12, i32 19, i32 11, i32 20, i32 10, i32 21, i32 9, i32 22, i32 8, i32 23>
  %words = bitcast <16 x i8> %shuffled to <4 x i32>
  %max = call <4 x i32> @llvm.smax.v4i32(<4 x i32> %words, <4 x i32> <i32 -1, i32 0, i32 -2147483648, i32 2147483647>)
  %halves = bitcast <4 x i32> %max to <8 x i16>
  %min = call <8 x i16> @llvm.smin.v8i16(<8 x i16> %halves, <8 x i16> zeroinitializer)
  %wide = bitcast <8 x i16> %min to i128
  %lanes = bitcast i128 %wide to <2 x i64>
  %sum = call <2 x i64> @llvm.uadd.sat.v2i64(<2 x i64> %lanes, <2 x i64> %insert)
  %difference = call <2 x i64> @llvm.usub.sat.v2i64(<2 x i64> %lanes, <2 x i64> %insert)
  %unsigned_cmp = icmp uge <2 x i64> %insert, %lanes
  %result = select <2 x i1> %unsigned_cmp, <2 x i64> %sum, <2 x i64> %difference
  store <2 x i64> %result, ptr %p, align 1
  %ret = extractelement <2 x i64> %result, i32 %i
  ret i64 %ret
}
""")
    vector_driver.write_text(r"""
#include <stdint.h>
#include <stdio.h>
#include <inttypes.h>
uint64_t vector_test(void *, uint32_t, uint64_t);
int main(void)
{
    for (unsigned i = 0; i < 256; ++i)
    {
        unsigned char b[17];
        for (unsigned j = 0; j < sizeof(b); ++j)
        {
            b[j] = (unsigned char)(i * 17u + j * 29u);
        }
        uint64_t result = vector_test(b + 1, i, UINT64_C(0x8000ffff7fff0001) ^ (UINT64_C(0x0101010101010101) * i));
        printf("%016" PRIx64 " ", result);
        for (unsigned j = 0; j < sizeof(b); ++j)
        {
            printf("%02x", (unsigned)b[j]);
        }
        puts("");
    }
    return 0;
}
""")
    run(CONVERTER, str(vector_ir), str(vector_c))
    expected_vector = None
    for opt in ("-O0", "-O2"):
        for implementation in (vector_ir, vector_c):
            executable = root / ("vector-test" + suffix)
            run(CLANG, "-std=c23", opt, str(implementation), str(vector_driver), "-o", str(executable))
            actual = run(str(executable)).stdout
            if expected_vector is None:
                expected_vector = actual
            assert actual == expected_vector, (implementation, opt)
    print("Vector differential: 256 cases, 768 comparisons PASS")

    # Binary32 conversions use raw bit patterns. Compare only LLVM-defined
    # fptosi inputs, including signed minima and the largest positive
    # binary32 value below the signed i32 upper bound.
    fp_ir = root / "fp.ll"
    fp_c = root / "fp.c"
    fp_driver = root / "fp_driver.c"
    fp_ir.write_text("""
define i32 @fp_roundtrip(i32 %bits) {
  %f = bitcast i32 %bits to float
  %r = bitcast float %f to i32
  ret i32 %r
}
define i32 @fp_convert(i32 %bits) {
  %f = bitcast i32 %bits to float
  %r = fptosi float %f to i32
  ret i32 %r
}
define i64 @fp_convert64(i32 %bits) {
  %f = bitcast i32 %bits to float
  %r = fptosi float %f to i64
  ret i64 %r
}
define i32 @fp_constant() {
  %r = fptosi float -1.750000e+00 to i32
  ret i32 %r
}
define i32 @fp_from_signed(i64 %v) {
  %f = sitofp i64 %v to float
  %r = bitcast float %f to i32
  ret i32 %r
}
define i32 @fp_from_unsigned(i64 %v) {
  %f = uitofp i64 %v to float
  %r = bitcast float %f to i32
  ret i32 %r
}
define i32 @fp_from_wide(i64 %hi, i64 %lo) {
  %h = zext i64 %hi to i128
  %l = zext i64 %lo to i128
  %s = shl i128 %h, 64
  %v = or i128 %s, %l
  %f = uitofp i128 %v to float
  %r = bitcast float %f to i32
  ret i32 %r
}
""")
    fp_driver.write_text(r"""
#include <stdint.h>
uint32_t fp_roundtrip(uint32_t);
uint32_t fp_convert(uint32_t);
uint64_t fp_convert64(uint32_t);
uint32_t fp_constant(void);
uint32_t fp_from_signed(uint64_t);
uint32_t fp_from_unsigned(uint64_t);
uint32_t fp_from_wide(uint64_t, uint64_t);
int main(void)
{
    const uint32_t bits[] = {0u, 0x80000000u, 1u, 0x80000001u, 0x3f7fffffu,
        0xbf7fffffu, 0x3f800000u, 0xbfe00000u, 0x40200000u, 0xc0200000u,
        0x4effffffu, 0xcf000000u};
    const uint32_t expected[] = {0u, 0u, 0u, 0u, 0u, 0u, 1u, UINT32_MAX,
        2u, UINT32_MAX - 1u, 0x7fffff80u, 0x80000000u};
    for (unsigned i = 0; i < sizeof(bits)/sizeof(bits[0]); ++i)
    {
        if (fp_roundtrip(bits[i]) != bits[i] || fp_convert(bits[i]) != expected[i])
        {
            return 1;
        }
        uint64_t want = expected[i];
        if ((expected[i] & 0x80000000u) != 0u)
        {
            want |= UINT64_C(0xffffffff00000000);
        }
        if (fp_convert64(bits[i]) != want)
        {
            return 2;
        }
    }
    if (fp_convert64(0xdf000000u) != UINT64_C(0x8000000000000000) ||
        fp_convert64(0x5effffffu) != UINT64_C(0x7fffff8000000000) ||
        fp_constant() != UINT32_MAX)
    {
        return 3;
    }
    // Independent IEEE binary32 encodings: ties to even, signed minima,
    // rounding across a power of two and unsigned i128 overflow.
    if (fp_from_signed(0u) != 0u ||
        fp_from_signed(16777217u) != 0x4b800000u ||
        fp_from_signed(16777219u) != 0x4b800002u ||
        fp_from_signed(UINT64_C(0x8000000000000000)) != 0xdf000000u ||
        fp_from_signed(UINT64_MAX) != 0xbf800000u ||
        fp_from_signed(UINT64_C(0x7fffffffffffffff)) != 0x5f000000u ||
        fp_from_unsigned(UINT64_MAX) != 0x5f800000u ||
        fp_from_wide(UINT64_C(0x8000000000000000), 0u) != 0x7f000000u ||
        fp_from_wide(UINT64_MAX, UINT64_MAX) != 0x7f800000u)
    {
        return 5;
    }
    const uint32_t patterns[] = {0x7f800000u, 0xff800000u, 0x7fc00001u, 0xffffffffu};
    for (unsigned i = 0; i < sizeof(patterns)/sizeof(patterns[0]); ++i)
    {
        if (fp_roundtrip(patterns[i]) != patterns[i])
        {
            return 4;
        }
    }
    return 0;
}
""")
    run(CONVERTER, str(fp_ir), str(fp_c))
    for opt in ("-O0", "-O2"):
        for implementation in (fp_ir, fp_c):
            executable = root / ("fp-test" + suffix)
            run(CLANG, "-std=c23", opt, str(implementation), str(fp_driver), "-o", str(executable))
            run(str(executable))
    print("Binary32 bitcast and defined fptosi boundary cases PASS")

    # VU-shaped generic LLVM operations, including the packed i4 mask,
    # 256-bit intermediate, binary32 vector cast and reduction.
    vu_ir = root / "vu_types.ll"
    vu_c = root / "vu_types.c"
    vu_driver = root / "vu_types_driver.c"
    vu_ir.write_text("""
declare <4 x i32> @llvm.abs.v4i32(<4 x i32>, i1 immarg)
declare <4 x i32> @llvm.ctlz.v4i32(<4 x i32>, i1 immarg)
declare i32 @llvm.vector.reduce.or.v4i32(<4 x i32>)
define i32 @vu_types(ptr %p) {
  %v = load <4 x i32>, ptr %p, align 1
  %f = sitofp <4 x i32> %v to <4 x float>
  %r = bitcast <4 x float> %f to <4 x i32>
  %wide = zext <4 x i32> %v to <4 x i64>
  %sum = add <4 x i64> %wide, %wide
  %small = trunc <4 x i64> %sum to <4 x i32>
  %abs = call <4 x i32> @llvm.abs.v4i32(<4 x i32> %small, i1 false)
  %clz = call <4 x i32> @llvm.ctlz.v4i32(<4 x i32> %abs, i1 false)
  %cmp = icmp slt <4 x i32> %v, zeroinitializer
  %mask = bitcast <4 x i1> %cmp to i4
  %toggle = xor i4 %mask, -1
  %unpack = bitcast i4 %toggle to <4 x i1>
  %result = select <4 x i1> %unpack, <4 x i32> %r, <4 x i32> %clz
  store <4 x i32> %result, ptr %p, align 1
  %reduce = call i32 @llvm.vector.reduce.or.v4i32(<4 x i32> %result)
  ret i32 %reduce
}
""")
    vu_driver.write_text(r"""
#include <stdint.h>
#include <stdio.h>
#include <inttypes.h>
uint32_t vu_types(void *);
int main(void)
{
    for (uint32_t i = 0; i < 256u; ++i)
    {
        uint32_t values[4] = {i * 16777217u, 0x80000000u ^ (i * 17u),
                              i * 0x1234567u, 0xffffffffu - i};
        uint32_t result = vu_types(values);
        printf("%08" PRIx32, result);
        for (unsigned lane = 0; lane < 4u; ++lane)
        {
            printf(" %08" PRIx32, values[lane]);
        }
        puts("");
    }
    return 0;
}
""")
    run(CONVERTER, str(vu_ir), str(vu_c))
    expected_vu = None
    for opt in ("-O0", "-O2"):
        for implementation in (vu_ir, vu_c):
            executable = root / ("vu-types-test" + suffix)
            run(CLANG, "-std=c23", opt, str(implementation), str(vu_driver), "-o", str(executable))
            actual = run(str(executable)).stdout
            if expected_vu is None:
                expected_vu = actual
            assert actual == expected_vu, (implementation, opt)
    print("VU-shaped vector differential: 256 cases, 768 comparisons PASS")

    # LLVM i1 memory and 256-bit history initialization must not rely
    # on C bool object representations or host vector extensions.
    history_ir = root / "history.ll"
    history_c = root / "history.c"
    history_driver = root / "history_driver.c"
    history_ir.write_text("""
target datalayout = "e-p:64:64-i64:64-v256:256"
define i32 @history(ptr %out, i32 %input) {
  %flag = alloca i1, align 1
  %ring = alloca [8 x i32], align 4
  %ready = alloca [144 x i32], align 4
  %previous = alloca [16 x i16], align 2
  store [144 x i32] zeroinitializer, ptr %ready, align 4
  store [16 x i16] zeroinitializer, ptr %previous, align 2
  %ready_end = getelementptr i32, ptr %ready, i32 143
  %previous_end = getelementptr i16, ptr %previous, i32 15
  %ready_value = load i32, ptr %ready_end, align 4
  %previous_value = load i16, ptr %previous_end, align 2
  %previous_word = zext i16 %previous_value to i32
  %zero = or i32 %ready_value, %previous_word
  %bit = trunc i32 %input to i1
  store i1 %bit, ptr %flag, align 1
  %seed = insertelement <8 x i32> poison, i32 %input, i32 0
  %splat = shufflevector <8 x i32> %seed, <8 x i32> poison, <8 x i32> zeroinitializer
  store <8 x i32> %splat, ptr %ring, align 4
  %slot = getelementptr [8 x i32], ptr %ring, i32 0, i32 7
  store i32 123, ptr %slot, align 4
  %read = load <8 x i32>, ptr %ring, align 4
  store <8 x i32> %read, ptr %out, align 1
  %last = load i1, ptr %flag, align 1
  %result = zext i1 %last to i32
  %checked = or i32 %result, %zero
  ret i32 %checked
}
define void @zero_arrays(ptr %p) {
  store [8 x i32] zeroinitializer, ptr %p, align 1
  %next = getelementptr i8, ptr %p, i32 32
  store [2 x [8 x i16]] zeroinitializer, ptr %next, align 1
  ret void
}
define i32 @flag_byte(ptr %p) {
  %value = load i1, ptr %p, align 1
  %result = zext i1 %value to i32
  store i1 %value, ptr %p, align 1
  ret i32 %result
}
""")
    history_driver.write_text(r"""
#include <stdint.h>
#include <string.h>
uint32_t history(void *, uint32_t);
uint32_t flag_byte(void *);
void zero_arrays(void *);
int main(void)
{
    for (uint32_t i = 0; i < 256u; ++i)
    {
        uint8_t cleared[66];
        memset(cleared, 0xff, sizeof(cleared));
        zero_arrays(cleared + 1);
        if (cleared[0] != 0xff || cleared[65] != 0xff)
        {
            return 4;
        }
        for (unsigned byte = 1u; byte < 65u; ++byte)
        {
            if (cleared[byte] != 0u)
            {
                return 5;
            }
        }
        uint8_t storage[33] = {0};
        uint32_t words[8];
        const uint32_t input = i * 0x1020305u;
        if (history(storage + 1, input) != (input & 1u) || storage[0] != 0)
        {
            return 1;
        }
        memcpy(words, storage + 1, sizeof(words));
        for (unsigned lane = 0; lane < 8; ++lane)
        {
            if (words[lane] != (lane == 7u ? 123u : input))
            {
                return 2;
            }
        }
        // Use canonical inputs for cross-backend comparisons: unused
        // padding bits of a sub-byte LLVM store need not be preserved.
        uint8_t flag = (uint8_t)(i & 1u);
        if (flag_byte(&flag) != (i & 1u) || (flag & 1u) != (i & 1u))
        {
            return 3;
        }
    }
    return 0;
}
""")
    run(CONVERTER, str(history_ir), str(history_c))
    for opt in ("-O0", "-O2"):
        for implementation in (history_ir, history_c):
            executable = root / ("history-test" + suffix)
            run(CLANG, "-std=c23", opt, str(implementation), str(history_driver), "-o", str(executable))
            run(str(executable))
    print("Boolean memory and 256-bit history boundary cases PASS")

    # Inventory the actual existing IOP lifter, not a hand-written proxy.
    iop = root / "iop.ll"
    iop.write_bytes(run(IOP_FIXTURE).stdout)
    assert run(IOP_FIXTURE).stdout == iop.read_bytes(), "monolithic IOP IR changed on repeat"
    # Both public target modes share the lifter; only the documented names differ.
    r3000a_ir = run(IOP_FIXTURE, "--r3000a").stdout
    assert r3000a_ir == iop.read_bytes().replace(b"IOP", b"R3000A").replace(b"iop_", b"r3000a_")
    # Check the emitted runtime template against its pre-refactor bytes.
    # The fixture uses stdout, which may translate LF to CRLF on Windows.
    iop_text = iop.read_bytes().replace(b"\r\n", b"\n")
    helper_start = iop_text.index(b"declare {i32, i1} @llvm.sadd.with.overflow.i32")
    helpers = iop_text[helper_start:helper_start + 3635]
    helper_fingerprint = 0xcbf29ce484222325
    for byte in helpers:
        helper_fingerprint = ((helper_fingerprint ^ byte) * 0x100000001b3) & 0xffffffffffffffff
    assert len(helpers) == 3635 and helper_fingerprint == 0xd7985a8595d42743
    inventory = dict(line.split("\t") for line in
                     run(CONVERTER, "--inventory", str(iop)).stdout.decode().splitlines())
    for key in ("opcode.load", "opcode.store", "opcode.getelementptr",
                "opcode.switch", "call.indirect", "opcode.sdiv"):
        assert int(inventory[key]) > 0, key
    print("IOP inventory:", inventory)
    iop_c = root / "iop.c"
    run(CONVERTER, str(iop), str(iop_c))
    repeated_iop_c = root / "iop-repeat.c"
    run(CONVERTER, str(iop), str(repeated_iop_c))
    assert repeated_iop_c.read_bytes() == iop_c.read_bytes(), "IOP C emission changed on repeat"
    iop_driver = Path(__file__).with_name("iop_driver.c")
    iop_ref = root / ("iop-reference" + suffix)
    run(CLANG, "-std=c23", "-O2", str(iop), str(iop_driver), "-o", str(iop_ref))
    expected_iop = run(str(iop_ref)).stdout
    assert expected_iop
    for opt in ("-O0", "-O2"):
        executable = root / ("iop-generated" + suffix)
        # Optimize the test harness separately; compare the two guest code
        # optimization levels without timing a 2 MiB RAM hash at O0.
        obj = root / "iop.o"
        run(CLANG, "-std=c23", opt, "-c", str(iop_c), "-o", str(obj))
        run(CLANG, "-std=c23", "-O2", str(obj), str(iop_driver), "-o", str(executable))
        actual = run(str(executable)).stdout
        if actual != expected_iop:
            offset = next((i for i, (x, y) in enumerate(zip(expected_iop, actual))
                           if x != y), min(len(expected_iop), len(actual)))
            raise AssertionError(f"IOP {opt}: first transcript mismatch at byte {offset}; "
                                 f"expected {len(expected_iop)} bytes, got {len(actual)}")
    print(f"IOP monolithic differential: 3072 cases, {len(expected_iop)} transcript bytes per backend")

    # Translate the actual split-region output, preserving separate TUs
    # and external dispatcher declarations. Compare split with split,
    # because region boundaries intentionally return to the scheduler.
    split = root / "split"
    split.mkdir()
    run(IOP_FIXTURE, str(split))
    modules = sorted(split.glob("*.ll"))
    assert len(modules) == 4
    # Independent second lift must reproduce every region, dispatcher and table.
    repeated_split = root / "split-repeat"
    repeated_split.mkdir()
    run(IOP_FIXTURE, str(repeated_split))
    assert sorted(path.name for path in repeated_split.glob("*.ll")) == [path.name for path in modules]
    for module in modules:
        assert (repeated_split / module.name).read_bytes() == module.read_bytes(), module.name
    r3000a_split = root / "r3000a-split"
    r3000a_split.mkdir()
    run(IOP_FIXTURE, "--r3000a", str(r3000a_split))
    assert sorted(path.name for path in r3000a_split.glob("*.ll")) == [path.name for path in modules]
    for module in modules:
        expected = module.read_bytes().replace(b"IOP", b"R3000A").replace(b"iop_", b"r3000a_")
        assert (r3000a_split / module.name).read_bytes() == expected, module.name
    split_ref = root / ("split-reference" + suffix)
    run(CLANG, "-std=c23", "-O2", *map(str, modules), str(iop_driver), "-o", str(split_ref))
    expected_split = run(str(split_ref)).stdout
    assert expected_split and expected_split != expected_iop
    sources = []
    for module in modules:
        output = module.with_suffix(".c")
        run(CONVERTER, str(module), str(output))
        sources.append(output)
    for opt in ("-O0", "-O2"):
        objects = []
        for source in sources:
            obj = source.with_suffix(".o")
            run(CLANG, "-std=c23", opt, "-c", str(source), "-o", str(obj))
            objects.append(obj)
        executable = root / ("split-generated" + suffix)
        run(CLANG, "-std=c23", "-O2", *map(str, objects), str(iop_driver), "-o", str(executable))
        actual = run(str(executable)).stdout
        if actual != expected_split:
            offset = next((i for i, (x, y) in enumerate(zip(expected_split, actual))
                           if x != y), min(len(expected_split), len(actual)))
            raise AssertionError(f"IOP split {opt}: first mismatch at byte {offset}")
    print(f"IOP split differential: 3072 cases, {len(expected_split)} transcript bytes per backend")
    # Load both implementations as complete AOT shared libraries and
    # inspect the actual exported registration ABI and callable entries.
    if sys.platform.startswith("linux") or sys.platform == "win32":
        windows = sys.platform == "win32"
        table_driver = Path(__file__).with_name("iop_table_driver.c")
        loader = root / ("iop-table-loader" + suffix)
        loader_flags = [] if windows else ["-ldl"]
        # The fixture exports the table on Windows; expose the two entry
        # functions explicitly for the same callable relocation checks as ELF.
        shared_flags = (["-shared", "-fuse-ld=lld",
                         "-Wl,/export:guest_entry,/export:guest_entry_region_1"]
                        if windows else ["-shared", "-fPIC"])
        extension = ".dll" if windows else ".so"
        run(CLANG, "-std=c23", "-O2", str(table_driver), *loader_flags, "-o", str(loader))
        native_lib = root / ("iop-native" + extension)
        run(CLANG, *shared_flags, "-O2", *map(str, modules), "-o", str(native_lib))
        expected_table = run(str(loader), str(native_lib)).stdout
        assert expected_table
        for opt in ("-O0", "-O2"):
            generated_lib = root / ("iop-c-" + opt[2:] + extension)
            run(CLANG, "-std=c23", *shared_flags, opt, *map(str, sources),
                "-o", str(generated_lib))
            assert run(str(loader), str(generated_lib)).stdout == expected_table, opt
        print("IOP AOT shared-library registration: PASS")
    # Evaluate C23 wide integers independently of backend support.
    probe_dir = Path(__file__).parent
    probe_ir = probe_dir / "bitint_probe.ll"
    probe_c = root / "bitint-translated.c"
    run(CONVERTER, str(probe_ir), str(probe_c))
    for opt in ("-O0", "-O2"):
        for label, implementation in (("native", probe_ir), ("translated", probe_c)):
            probe = root / ("bitint-probe" + suffix)
            run(CLANG, "-std=c23", opt, str(probe_dir / "bitint_probe.c"),
                str(implementation), "-o", str(probe))
            print(label, opt, run(str(probe)).stdout.decode().strip())
    print("LLVM-to-C foundation: PASS")
