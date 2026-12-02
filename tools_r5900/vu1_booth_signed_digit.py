"""P45: exact Booth signed-digit row lowering for authenticated program 52."""
import hashlib
import re

from vu1_clz_experiment import function, logged, require, PROGRAM_SHA

ROW_SHA = "61231e816a758496d68178bb1ebc6a55bdb3a98dd267b27a9465501fd1fc489e"
ROW = "vu_mul_booth_row4"
DELTA = "vu_mul_correction_delta4"
MUL = "vu_mul4"
NEW = """  %low_bit = and <4 x i32> %code, <i32 1, i32 1, i32 1, i32 1>
  %middle_sign = lshr <4 x i32> %code, <i32 1, i32 1, i32 1, i32 1>
  %middle_bit = and <4 x i32> %middle_sign, <i32 1, i32 1, i32 1, i32 1>
  %sign_weight = and <4 x i32> %middle_sign, <i32 2, i32 2, i32 2, i32 2>
  %positive_digit = add <4 x i32> %low_bit, %middle_bit
  %digit = sub <4 x i32> %positive_digit, %sign_weight
  %negative = icmp slt <4 x i32> %digit, zeroinitializer
  %product = mul <4 x i32> %base, %digit
  %carry = select <4 x i1> %negative, <4 x i32> %position, <4 x i32> zeroinitializer
  %row = sub <4 x i32> %product, %carry
"""


def transform_booth(raw):
    require(hashlib.sha256(raw).hexdigest() == PROGRAM_SHA, "P45 program52 identity differs")
    ir = raw.decode("utf-8").replace("\r\n", "\n")
    old = function(ir, ROW)
    require(hashlib.sha256(old.encode()).hexdigest() == ROW_SHA and
            ir.count("@" + ROW + "(") == 17, "P45 row helper or callers differ")
    # Every call has a code masked to 0..7 and a constant even shift 0..14.
    for caller in ("vu_mul_correct4", DELTA):
        body = function(ir, caller)
        for i in range(8):
            require(re.search(r"(?m)^  %code" + str(i) +
                              r" = and <4 x i32> [^\n]+, <i32 7, i32 7, i32 7, i32 7>$", body)
                    is not None and
                    f"<4 x i32> %code{i}, i32 {2*i})" in body,
                    "P45 bounded Booth caller differs")
    # d = b0+b1-2*b2. Negative rows are one's complement at the row
    # position: -magnitude-position, with position returned separately.
    new = old[:old.index("  %twice =")] + NEW + old[old.index("  %out0 ="):]
    changed = ir.replace(old, new, 1)
    require(function(changed, DELTA) == function(ir, DELTA) and
            function(changed, MUL) == function(ir, MUL), "P45 changed non-row arithmetic")
    if b"\r\n" in raw:
        changed = changed.replace("\n", "\r\n")
    return changed.encode(), ir, old, new


def probe_ir(ir, old, new):
    csa = function(ir, "vu_mul_csa4")
    delta = function(ir, DELTA)
    mul = function(ir, MUL)
    new_delta = delta.replace("@" + DELTA + "(", "@candidate_delta(").replace(
        "@" + ROW + "(", "@candidate_row(")
    new_mul = mul.replace("@" + MUL + "(", "@candidate_mul(").replace(
        "@" + DELTA + "(", "@candidate_delta(")
    wrappers = []
    for name, args, original, candidate, fields in (
        ("compare_row", "ptr %a, ptr %b, i32 %shift", ROW, "candidate_row", ["<4 x i32>", "<4 x i32>"]),
        ("compare_mul", "ptr %a, ptr %b", MUL, "candidate_mul", ["<4 x i32>", "<4 x i1>", "<4 x i1>"]),
    ):
        ret = "{ " + ", ".join(fields) + " }"
        call_args = "<4 x i32> %x, <4 x i32> %y" + (", i32 %shift" if name == "compare_row" else "")
        lines = [f"define i32 @{name}({args}) {{",
                 "  %x = load <4 x i32>, ptr %a, align 4",
                 "  %y = load <4 x i32>, ptr %b, align 4",
                 f"  %o = call {ret} @{original}({call_args})",
                 f"  %n = call {ret} @{candidate}({call_args})"]
        prev = None
        for i, typ in enumerate(fields):
            lines.extend((f"  %o{i} = extractvalue {ret} %o, {i}",
                          f"  %n{i} = extractvalue {ret} %n, {i}",
                          f"  %eq{i} = icmp eq {typ} %o{i}, %n{i}"))
            if prev is None:
                prev = f"%eq{i}"
            else:
                lines.append(f"  %all{i} = and <4 x i1> {prev}, %eq{i}")
                prev = f"%all{i}"
        lines.extend((f"  %mask = bitcast <4 x i1> {prev} to i4", "  %ok = icmp eq i4 %mask, -1",
                      "  %result = zext i1 %ok to i32", "  ret i32 %result", "}"))
        wrappers.append("\n".join(lines))
    wrappers.append("""define i32 @compare_delta(ptr %a, ptr %b, ptr %f, ptr %m) {
  %x = load <4 x i32>, ptr %a, align 4
  %y = load <4 x i32>, ptr %b, align 4
  %full = load <4 x i32>, ptr %f, align 4
  %mask = load <4 x i32>, ptr %m, align 4
  %needs = icmp ne <4 x i32> %mask, zeroinitializer
  %o = call <4 x i32> @vu_mul_correction_delta4(<4 x i32> %x, <4 x i32> %y, <4 x i32> %full, <4 x i1> %needs)
  %n = call <4 x i32> @candidate_delta(<4 x i32> %x, <4 x i32> %y, <4 x i32> %full, <4 x i1> %needs)
  %eq = icmp eq <4 x i32> %o, %n
  %bits = bitcast <4 x i1> %eq to i4
  %ok = icmp eq i4 %bits, -1
  %result = zext i1 %ok to i32
  ret i32 %result
}""")
    return "\n\n".join((old, new.replace("@" + ROW + "(", "@candidate_row("),
                        csa, delta, new_delta, mul, new_mul, *wrappers)) + "\n"


DRIVER = r"""#include <stdint.h>
#include <stdio.h>
extern int compare_row(const uint32_t*, const uint32_t*, int);
extern int compare_delta(const uint32_t*, const uint32_t*, const uint32_t*, const uint32_t*);
extern int compare_mul(const uint32_t*, const uint32_t*);
static uint32_t rng = 0x51b00745u;
static uint32_t next_bits(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}
int main(void)
{
    const uint32_t edge[] = {0,1,2,0x7fff,0x8000,0x7fffff,0x800000,0xffffff,0x7fffffff,0x80000000u,0xfffffffeu,0xffffffffu};
    uint32_t a[4], b[4], f[4], m[4];
    uint64_t rows = 0, deltas = 0, muls = 0;
    for (int shift = 0; shift <= 14; shift += 2)
    {
        for (uint32_t k = 0; k < 12; ++k)
        {
            for (uint32_t code = 0; code < 8; code += 4)
            {
                for (uint32_t lane = 0; lane < 4; ++lane)
                {
                    a[lane] = edge[k];
                    b[lane] = code + lane;
                }
                if (!compare_row(a,b,shift))
                {
                    return 1;
                }
                rows += 4;
            }
        }
    }
    for (uint32_t i = 0; i < (1u << 20); ++i)
    {
        for (uint32_t lane = 0; lane < 4; ++lane)
        {
            a[lane] = next_bits();
            b[lane] = next_bits() & 7u;
        }
        if (!compare_row(a,b,(int)((i & 7u)*2u)))
        {
            return 2;
        }
        rows += 4;
        for (uint32_t lane = 0; lane < 4; ++lane)
        {
            a[lane] = (next_bits() & 0x7fffffu) | 0x800000u;
            b[lane] = (next_bits() & 0x7fffffu) | 0x800000u;
            f[lane] = a[lane]*b[lane];
            m[lane] = (i >> lane) & 1u;
        }
        if (!compare_delta(a,b,f,m))
        {
            return 3;
        }
        deltas += 4;
        for (uint32_t lane = 0; lane < 4; ++lane)
        {
            a[lane] = next_bits();
            b[lane] = (i & 1u) ? next_bits() : ((next_bits() & 0xff800000u) | (next_bits() & 0x7fu));
        }
        if (!compare_mul(a,b))
        {
            return 4;
        }
        muls += 4;
    }
    printf("%llu row, %llu delta, %llu mul lanes exact\n",
           (unsigned long long)rows, (unsigned long long)deltas, (unsigned long long)muls);
    return rows == 4195072ull && deltas == 4194304ull && muls == 4194304ull ? 0 : 5;
}
"""


def test_booth(clang, flags, ir, old, new, directory, env, archived):
    directory.mkdir()
    source, driver = directory / "compare.ll", directory / "driver.c"
    source.write_text(probe_ir(ir, old, new), encoding="utf-8")
    driver.write_text(DRIVER, encoding="ascii")
    archived.extend((source, driver))
    common = [flag for flag in flags if not re.fullmatch(r"-O(?:[0-3szg]|fast)", flag)]
    for opt in (0, 3):
        obj, exe = directory / f"compare-O{opt}.obj", directory / f"compare-O{opt}.exe"
        logged([clang, *common, f"-O{opt}", "-c", source, "-o", obj],
               directory / f"compile-O{opt}.log", env, archived)
        logged([clang, "-O2", driver, obj, "-o", exe],
               directory / f"link-O{opt}.log", env, archived)
        log = directory / f"run-O{opt}.log"
        logged([exe], log, env, archived)
        require(log.read_bytes().strip() == b"4195072 row, 4194304 delta, 4194304 mul lanes exact",
                "P45 differential probe failed")
    return {"optimization_levels": [0, 3], "row_lanes_per_opt": 4195072,
            "delta_lanes_per_opt": 4194304, "mul_lanes_per_opt": 4194304}
