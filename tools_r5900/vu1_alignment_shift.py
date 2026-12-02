"""P43: remove redundant exponent-alignment clamps on AVX2, exact VU1 IR."""
import hashlib
import re
from pathlib import Path

from replay_ee_dedup_experiment import sha
from vu1_clz_experiment import function, logged, require, PROGRAM_SHA, CALLER_SHA, HELPER_SHA

DECL = "declare <4 x i32> @llvm.x86.avx2.psrlv.d(<4 x i32>, <4 x i32>)"
OLD = """  %sa = call <4 x i32> @llvm.umin.v4i32(<4 x i32> %da, <4 x i32> <i32 25, i32 25, i32 25, i32 25>)
  %sb = call <4 x i32> @llvm.umin.v4i32(<4 x i32> %db, <4 x i32> <i32 25, i32 25, i32 25, i32 25>)
  %aligned_a = lshr <4 x i32> %ma, %sa
  %aligned_b = lshr <4 x i32> %mb, %sb"""
NEW = """  %aligned_a = call <4 x i32> @llvm.x86.avx2.psrlv.d(<4 x i32> %ma, <4 x i32> %da)
  %aligned_b = call <4 x i32> @llvm.x86.avx2.psrlv.d(<4 x i32> %mb, <4 x i32> %db)"""
RET = "{ <4 x i32>, <4 x i1>, <4 x i1> }"


def transform_shift(raw):
    require(hashlib.sha256(raw).hexdigest() == PROGRAM_SHA, "P43 program52 identity differs")
    ir = raw.decode("utf-8").replace("\r\n", "\n")
    original = function(ir, "vu_add4")
    clz = function(ir, "vu_clz26_4")
    require(hashlib.sha256(original.encode()).hexdigest() == CALLER_SHA and
            hashlib.sha256(clz.encode()).hexdigest() == HELPER_SHA,
            "P43 exact bounded helper differs")
    require(original.count(OLD) == 1 and ir.count("@llvm.x86.avx2.psrlv.d") == 0,
            "P43 alignment anchor differs")
    # ma,mb < 2**25 and da,db are unsigned differences of byte exponents.
    # For counts 0..24, the same shift is performed. For 25..31, either
    # shift discards every possible set bit; >=32 AVX2 returns zero.
    # Unlike a plain LLVM lshr with a large count, PSRLVD is defined.
    candidate = original.replace(OLD, NEW, 1)
    changed = ir.replace(original, candidate, 1) + "\n" + DECL + "\n"
    if b"\r\n" in raw:
        changed = changed.replace("\n", "\r\n")
    return changed.encode(), original, candidate, clz


def probe_ir(original, candidate, clz):
    candidate = candidate.replace("@vu_add4(", "@vu_add4_candidate(", 1)
    return clz + "\n" + original + "\n" + candidate + "\n" + f"""
define i32 @compare_add(ptr %lhs, ptr %rhs, i32 %sub) {{
  %a = load <4 x i32>, ptr %lhs, align 4
  %b = load <4 x i32>, ptr %rhs, align 4
  %s = icmp ne i32 %sub, 0
  %o = call {RET} @vu_add4(<4 x i32> %a, <4 x i32> %b, i1 %s)
  %n = call {RET} @vu_add4_candidate(<4 x i32> %a, <4 x i32> %b, i1 %s)
  %ob = extractvalue {RET} %o, 0
  %nb = extractvalue {RET} %n, 0
  %oo = extractvalue {RET} %o, 1
  %no = extractvalue {RET} %n, 1
  %ou = extractvalue {RET} %o, 2
  %nu = extractvalue {RET} %n, 2
  %bits = icmp eq <4 x i32> %ob, %nb
  %over = icmp eq <4 x i1> %oo, %no
  %under = icmp eq <4 x i1> %ou, %nu
  %bo = and <4 x i1> %bits, %over
  %all = and <4 x i1> %bo, %under
  %mask = bitcast <4 x i1> %all to i4
  %ok = icmp eq i4 %mask, -1
  %ret = zext i1 %ok to i32
  ret i32 %ret
}}
declare <4 x i32> @llvm.umax.v4i32(<4 x i32>, <4 x i32>)
declare <4 x i32> @llvm.umin.v4i32(<4 x i32>, <4 x i32>)
declare <4 x i32> @llvm.abs.v4i32(<4 x i32>, i1 immarg)
""" + DECL + "\n"


DRIVER = r"""#include <stdint.h>
#include <stdio.h>

extern int compare_add(const uint32_t*, const uint32_t*, int);
static uint32_t rng = 0x715a3f29u;

static uint32_t next_bits(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

int main(void)
{
    const uint32_t edge[8] = {0, 1, 2, 0x3fffff, 0x400000, 0x7ffffd, 0x7ffffe, 0x7fffff};
    uint32_t a[4], b[4];
    uint64_t comparisons = 0;
    for (uint32_t ea = 0; ea < 256; ++ea)
    {
        for (uint32_t eb = 0; eb < 256; ++eb)
        {
            for (uint32_t k = 0; k < 8; ++k)
            {
                for (uint32_t lane = 0; lane < 4; ++lane)
                {
                    a[lane] = (ea << 23) | edge[k] | ((lane & 1u) << 31);
                    b[lane] = (eb << 23) | edge[(k + lane) & 7u] | ((lane >> 1) << 31);
                }
                if (!compare_add(a, b, 0) || !compare_add(a, b, 1))
                {
                    printf("edge mismatch ea=%u eb=%u k=%u\n", ea, eb, k);
                    return 1;
                }
                comparisons += 8;
            }
        }
    }
    for (uint32_t i = 0; i < (1u << 20); ++i)
    {
        for (uint32_t lane = 0; lane < 4; ++lane)
        {
            a[lane] = next_bits();
            b[lane] = next_bits();
        }
        if (!compare_add(a, b, 0) || !compare_add(a, b, 1))
        {
            printf("random mismatch at %u\n", i);
            return 1;
        }
        comparisons += 8;
    }
    printf("%llu exact add/sub lanes\n", (unsigned long long)comparisons);
    return comparisons == 12582912ull ? 0 : 1;
}
"""


def test_shift(clang, flags, original, candidate, clz, directory, env, archived):
    directory.mkdir()
    ir, driver = directory / "compare.ll", directory / "driver.c"
    ir.write_text(probe_ir(original, candidate, clz), encoding="utf-8")
    driver.write_text(DRIVER, encoding="ascii")
    archived.extend((ir, driver))
    common = [flag for flag in flags if not re.fullmatch(r"-O(?:[0-3szg]|fast)", flag)]
    for opt in (0, 3):
        obj, exe = directory / f"compare-O{opt}.obj", directory / f"compare-O{opt}.exe"
        logged([clang, *common, f"-O{opt}", "-c", ir, "-o", obj],
               directory / f"compile-O{opt}.log", env, archived)
        logged([clang, "-O2", driver, obj, "-o", exe],
               directory / f"link-O{opt}.log", env, archived)
        log = directory / f"run-O{opt}.log"
        logged([exe], log, env, archived)
        require(b"12582912 exact add/sub lanes" in log.read_bytes(), "P43 differential probe failed")
    return {"lanes_per_opt": 12582912, "optimization_levels": [0, 3],
            "all_exponent_pairs": 65536, "random_vectors": 1048576}
