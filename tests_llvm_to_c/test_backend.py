"""Exercise real IR parsing, C compilation, execution, and fail-closed output."""
from pathlib import Path
import subprocess
import sys
import tempfile

CONVERTER, CLANG, IOP_FIXTURE = sys.argv[1:]

IR = """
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
"""

DRIVER = r"""
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
uint32_t guest_scalar(uint32_t, uint32_t);
uint32_t guest_loop(uint32_t, uint32_t, uint32_t);
uint64_t guest_wide(uint64_t, uint64_t);
int main(void)
{
    const uint32_t a[] = {0, 1, 31, 32, 65535, 0x80000000u, 0xffffffffu};
    for (unsigned i = 0; i < sizeof(a)/sizeof(a[0]); ++i)
        for (unsigned j = 0; j < sizeof(a)/sizeof(a[0]); ++j)
        {
            printf("%08" PRIx32 "\n", guest_scalar(a[i], a[j]));
            printf("%08" PRIx32 "\n", guest_loop(a[i], a[j], j));
            printf("%016" PRIx64 "\n",
                guest_wide(((uint64_t)a[i] << 32) | a[j], a[j]));
        }
    return 0;
}
"""


def run(*args):
    return subprocess.run(args, check=True, capture_output=True)


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    ir = root / "fixture.ll"
    source = root / "fixture.c"
    driver = root / "driver.c"
    ir.write_text(IR, encoding="utf-8")
    driver.write_text(DRIVER, encoding="utf-8")
    run(CONVERTER, str(ir), str(source))
    first = source.read_bytes()
    run(CONVERTER, str(ir), str(source))
    assert source.read_bytes() == first
    suffix = ".exe" if sys.platform == "win32" else ""
    reference = root / ("reference" + suffix)
    run(CLANG, "-O2", str(ir), str(driver), "-o", str(reference))
    expected = run(str(reference)).stdout
    for opt in ("-O0", "-O2"):
        generated = root / ("generated" + suffix)
        run(CLANG, "-std=c11", opt, str(source), str(driver), "-o", str(generated))
        assert run(str(generated)).stdout == expected, opt

    # Reject unsupported instructions and malformed IR without replacing output.
    for unsupported in (
        "define i32 @f(ptr %p) { %v = load i32, ptr %p ret i32 %v }",
        "define i32 @f(i32 %a) { %v = udiv i32 %a, 3 ret i32 %v }",
        "define i32 @f() { ret i32 poison }",
        "not LLVM IR",
    ):
        ir.write_text(unsupported, encoding="utf-8")
        result = subprocess.run([CONVERTER, str(ir), str(source)], capture_output=True)
        assert result.returncode != 0 and result.stderr, unsupported
        assert source.read_bytes() == first

    # Inventory the actual existing IOP lifter, not a hand-written proxy.
    iop = root / "iop.ll"
    iop.write_bytes(run(IOP_FIXTURE).stdout)
    inventory = dict(line.split("\t") for line in
                     run(CONVERTER, "--inventory", str(iop)).stdout.decode().splitlines())
    for key in ("opcode.load", "opcode.store", "opcode.getelementptr",
                "opcode.switch", "call.indirect", "opcode.sdiv"):
        assert int(inventory[key]) > 0, key
    print("IOP inventory:", inventory)
    result = subprocess.run([CONVERTER, str(iop), str(source)], capture_output=True)
    assert result.returncode != 0 and source.read_bytes() == first
    print("LLVM-to-C foundation: PASS")
