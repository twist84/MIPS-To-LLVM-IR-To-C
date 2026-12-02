#!/usr/bin/env python3
"""P46: exact native helper microbenchmark, not a gameplay performance gate."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

from replay_vif1_join_attribution import (
    require, repeat_pgo_batch_order, summarize_repeat_pgo_batch, reconcile_batched_worker,
)
from replay_vu1_native_hot_capture import TRANSPORT
from replay_vu1_booth_signed_digit import P44_SHA
from replay_ee_graphics_profile import normalize
from replay_ee_dedup_experiment import sha
from vu1_clz_experiment import function, logged, zen2_target_evidence, PROGRAM_SHA
from vu1_booth_signed_digit import ROW, DELTA, MUL, ROW_SHA, probe_ir, DRIVER

P45_SHA = "511c686b24c5aaf1156e77f117933f71c8c762eddde86216d16d212a4f726008"
DELTA_SHA = "e92ecc6a6d6ec7891b6b6278a8245da1c402c7a966285fa31749dc4f024e417c"
CSA_SHA = "06bf2cb41a3cd9f034d1d2ffa2c1986818a2c22ebecfbfe7e51f72eb1c69a5ef"
CSA = "vu_mul_csa4"
VARIANTS = ("original", "signed", "narrow", "boolean")
BOOLEAN = """  %code_half = lshr <4 x i32> %code, <i32 1, i32 1, i32 1, i32 1>
  %code_xor = xor <4 x i32> %code, %code_half
  %single_bit = and <4 x i32> %code_xor, <i32 1, i32 1, i32 1, i32 1>
  %double_bit = and <4 x i32> %code_xor, <i32 2, i32 2, i32 2, i32 2>
  %single = icmp ne <4 x i32> %single_bit, zeroinitializer
  %adjacent_diff = icmp ne <4 x i32> %double_bit, zeroinitializer
  %not_single = xor <4 x i1> %single, <i1 true, i1 true, i1 true, i1 true>
  %double = and <4 x i1> %not_single, %adjacent_diff
  %twice = shl <4 x i32> %base, <i32 1, i32 1, i32 1, i32 1>
  %one_part = select <4 x i1> %single, <4 x i32> %base, <4 x i32> zeroinitializer
  %two_part = select <4 x i1> %double, <4 x i32> %twice, <4 x i32> zeroinitializer
  %magnitude = or <4 x i32> %one_part, %two_part
  %active = or <4 x i1> %single, %double
  %sign_bit = icmp uge <4 x i32> %code, <i32 4, i32 4, i32 4, i32 4>
  %negative = and <4 x i1> %active, %sign_bit
  %mask = sub <4 x i32> zeroinitializer, %position
  %inversion = select <4 x i1> %negative, <4 x i32> %mask, <4 x i32> zeroinitializer
  %row = xor <4 x i32> %magnitude, %inversion
  %carry = select <4 x i1> %negative, <4 x i32> %position, <4 x i32> zeroinitializer
"""


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def narrow_vectors(source):
    return re.sub(r"<i32 [^>]+>", lambda m: m.group().replace("i32", "i16"),
                  source.replace("<4 x i32>", "<4 x i16>"))


def build_variants(raw, signed_raw):
    require(digest(raw) == PROGRAM_SHA, "P46 original program differs")
    ir = raw.decode("utf-8").replace("\r\n", "\n")
    signed = signed_raw.decode("utf-8").replace("\r\n", "\n")
    row, csa, delta = (function(ir, name) for name in (ROW, CSA, DELTA))
    require([digest(x.encode()) for x in (row, csa, delta)] == [ROW_SHA, CSA_SHA, DELTA_SHA],
            "P46 helper identity differs")
    signed_row = function(signed, ROW)
    require(signed.replace(signed_row, row, 1) == ir, "P45 changed more than row helper")
    boolean_row = row[:row.index("  %twice =")] + BOOLEAN + row[row.index("  %out0 ="):]
    # All arithmetic feeding bit 15 is modulo 2^16: the CSA and row operations
    # use only adds, subtractions, left shifts, masks, and Boolean operators.
    # mb's code extraction is unchanged in the low 16 bits (highest code 15:13).
    nr = narrow_vectors(row).replace("@" + ROW + "(", "@vu_mul_booth_row16_4(")
    nr = nr.replace("i32 %shift", "i16 %shift").replace("shl i32 1", "shl i16 1")
    nr = nr.replace("i32 %position_scalar", "i16 %position_scalar")
    nr = nr.replace("<4 x i16> zeroinitializer\n  %position_scalar",
                    "<4 x i32> zeroinitializer\n  %position_scalar")
    nr = nr.replace("<4 x i16> zeroinitializer\n  %base", "<4 x i32> zeroinitializer\n  %base")
    nc = narrow_vectors(csa).replace("@" + CSA + "(", "@vu_mul_csa16_4(")
    nd = narrow_vectors(delta).replace("@" + ROW + "(", "@vu_mul_booth_row16_4(")
    nd = nd.replace("@" + CSA + "(", "@vu_mul_csa16_4(")
    nd = re.sub(r", i32 (\d+)\)", r", i16 \1)", nd)
    header = delta.splitlines()[0].replace("%ma,", "%ma32,").replace("%mb,", "%mb32,")
    header = header.replace("%full_low,", "%full_low32,")
    nd = nd.replace(nd.splitlines()[0], header, 1)
    nd = nd.replace("entry:\n", """entry:
  %ma = trunc <4 x i32> %ma32 to <4 x i16>
  %mb = trunc <4 x i32> %mb32 to <4 x i16>
  %full_low = trunc <4 x i32> %full_low32 to <4 x i16>
""", 1)
    nd = nd.replace("  ret <4 x i16> %delta",
                    "  %wide_delta = zext <4 x i16> %delta to <4 x i32>\n  ret <4 x i32> %wide_delta")
    narrow = nr + "\n\n" + nc + "\n\n" + nd
    return ir, row, {
        "original": (row, delta),
        "signed": (signed_row, delta),
        "narrow": (row, narrow),
        "boolean": (boolean_row, delta),
    }


def differential_ir(ir, row, variant):
    replacement, delta = variant
    probe = probe_ir(ir, row, replacement)
    original = function(probe, "candidate_delta")
    if delta != function(ir, DELTA):
        probe = probe.replace(original, delta.replace("@" + DELTA + "(", "@candidate_delta("), 1)
    return probe


def benchmark_ir(ir, variant, label):
    row, delta = variant
    ret = "{ <4 x i32>, <4 x i1>, <4 x i1> }"
    wrappers = """
define void @bench_delta_LABEL(ptr %a, ptr %b, ptr %f, ptr %m, ptr %out) {
  %x = load <4 x i32>, ptr %a, align 4
  %y = load <4 x i32>, ptr %b, align 4
  %full = load <4 x i32>, ptr %f, align 4
  %mask = load <4 x i32>, ptr %m, align 4
  %needs = icmp ne <4 x i32> %mask, zeroinitializer
  %result = call <4 x i32> @vu_mul_correction_delta4(<4 x i32> %x, <4 x i32> %y, <4 x i32> %full, <4 x i1> %needs)
  store <4 x i32> %result, ptr %out, align 4
  ret void
}
define void @bench_mul_LABEL(ptr %a, ptr %b, ptr %f, ptr %m, ptr %out) {
  %x = load <4 x i32>, ptr %a, align 4
  %y = load <4 x i32>, ptr %b, align 4
  %result = call RET @vu_mul4(<4 x i32> %x, <4 x i32> %y)
  %bits = extractvalue RET %result, 0
  %overflow = extractvalue RET %result, 1
  %underflow = extractvalue RET %result, 2
  %o = zext <4 x i1> %overflow to <4 x i32>
  %u = zext <4 x i1> %underflow to <4 x i32>
  %out_o = getelementptr i32, ptr %out, i32 4
  %out_u = getelementptr i32, ptr %out, i32 8
  store <4 x i32> %bits, ptr %out, align 4
  store <4 x i32> %o, ptr %out_o, align 4
  store <4 x i32> %u, ptr %out_u, align 4
  ret void
}
"""
    return "\n\n".join((row, function(ir, CSA), delta, function(ir, MUL),
                        wrappers.replace("LABEL", label).replace("RET", ret)))


BENCH = r"""#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

typedef void (*kernel)(const uint32_t*, const uint32_t*, const uint32_t*, const uint32_t*, uint32_t*);
#define DECLARE(n) \
    extern void bench_delta_##n(const uint32_t*, const uint32_t*, const uint32_t*, const uint32_t*, uint32_t*); \
    extern void bench_mul_##n(const uint32_t*, const uint32_t*, const uint32_t*, const uint32_t*, uint32_t*)
DECLARE(original);
DECLARE(signed);
DECLARE(narrow);
DECLARE(boolean);

enum { count = 4096, passes = 512, variants = 4 };
struct sample { uint32_t a[4], b[4], full[4], mask[4]; };
static struct sample data[count];
static uint32_t rng = 0x51b00746u;
static uint32_t next_bits(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void prepare_data(int mode)
{
    rng = 0x51b00746u;
    for (int i = 0; i < count; ++i)
    {
        for (int lane = 0; lane < 4; ++lane)
        {
            uint32_t a = next_bits(), b = next_bits();
            if (mode == 0)
            {
                a = (a & 0x7fffffu) | 0x800000u;
                b = (b & 0x7fffffu) | 0x800000u;
            }
            else if (mode == 2 && ((i + lane) & 3) == 0)
            {
                b &= 0xff800000u;
                b |= 0x3f800000u;
            }
            data[i].a[lane] = a;
            data[i].b[lane] = b;
            data[i].full[lane] = a * b;
            data[i].mask[lane] = (i >> lane) & 1u;
        }
    }
}

static uint64_t run(kernel fn, int words, int repetitions)
{
    uint64_t checksum = 0;
    for (int p = 0; p < repetitions; ++p)
    {
        for (int i = 0; i < count; ++i)
        {
            uint32_t out[12] = {0};
            const struct sample* s = &data[i];
            fn(s->a, s->b, s->full, s->mask, out);
            for (int k = 0; k < words; ++k)
            {
                checksum += out[k];
            }
        }
    }
    return checksum;
}

int main(void)
{
    kernel delta[variants] = {bench_delta_original, bench_delta_signed, bench_delta_narrow, bench_delta_boolean};
    kernel mul[variants] = {bench_mul_original, bench_mul_signed, bench_mul_narrow, bench_mul_boolean};
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0)
    {
        return 1;
    }
    puts("mode,block,variant,calls,seconds,checksum");
    for (int mode = 0; mode < 3; ++mode)
    {
        prepare_data(mode);
        kernel* table = mode == 0 ? delta : mul;
        int words = mode == 0 ? 4 : 12;
        for (int i = 0; i < count; ++i)
        {
            uint32_t expected[12] = {0};
            const struct sample* s = &data[i];
            table[0](s->a,s->b,s->full,s->mask,expected);
            for (int v = 1; v < variants; ++v)
            {
                uint32_t actual[12] = {0};
                table[v](s->a,s->b,s->full,s->mask,actual);
                if (memcmp(expected, actual, (size_t)words * sizeof(uint32_t)) != 0)
                {
                    return 2;
                }
            }
        }
        uint64_t expected = run(table[0], words, 1) * passes;
        for (int block = 0; block < variants; ++block)
        {
            for (int slot = 0; slot < variants; ++slot)
            {
                int v = (slot + block) % variants;
                LARGE_INTEGER start, end;
                (void)run(table[v], words, 2);
                if (!QueryPerformanceCounter(&start))
                {
                    return 3;
                }
                uint64_t checksum = run(table[v], words, passes);
                if (!QueryPerformanceCounter(&end) || end.QuadPart <= start.QuadPart || checksum != expected)
                {
                    return 4;
                }
                printf("%d,%d,%d,%d,%.9f,%llu\n", mode,block,v,count*passes,
                       (double)(end.QuadPart-start.QuadPart)/(double)frequency.QuadPart,
                       (unsigned long long)checksum);
            }
        }
    }
    return 0;
}
"""


def parse_benchmark(raw):
    import csv
    import math
    rows = []
    seen = set()
    checksums = {}
    for r in csv.DictReader(io.StringIO(raw)):
        require(set(r) == {"mode", "block", "variant", "calls", "seconds", "checksum"},
                "P46 benchmark columns differ")
        m, b, v, calls, checksum = (int(r[k]) for k in ("mode", "block", "variant", "calls", "checksum"))
        seconds = float(r["seconds"])
        require(0 <= m < 3 and 0 <= b < 4 and 0 <= v < 4 and (m,b,v) not in seen and
                calls == 4096*512 and math.isfinite(seconds) and seconds > 0 and
                0 <= checksum < 2**64, "P46 benchmark row invalid")
        seen.add((m,b,v))
        require(checksums.setdefault(m,checksum) == checksum, "P46 benchmark checksum differs")
        rows.append(dict(mode=m, block=b, variant=VARIANTS[v], calls=calls,
                         seconds=seconds, checksum=checksum, ns_per_call=seconds*1e9/calls))
    require(len(seen) == 48, "P46 incomplete benchmark")
    return rows


def authenticate(p44, p45):
    require(sha(p44) == P44_SHA and sha(p45) == P45_SHA, "P44/P45 archive SHA differs")
    with zipfile.ZipFile(p44) as old, zipfile.ZipFile(p45) as new:
        require(old.testzip() is None and new.testzip() is None, "prior archive CRC failure")
        a, b = (json.loads(z.read("join-attribution.json")) for z in (old,new))
        require(a["observed_equivalence"] and b["observed_equivalence"] and
                a["error"] is None and b["error"] is None and
                not b["comparison"]["all_groups_above_noise"] and a["inputs"] == b["inputs"] and
                a["inventory_sha256"] == b["inventory_sha256"], "prior receipt differs")
        for n in ("report.json","stdout.log","gs-webgpu.ppm"):
            require(old.read("p22-reference/"+n) == new.read("p22-reference/"+n), "P22 reference differs")
        expected = normalize(json.loads(new.read("p22-reference/report.json")))
        trace = [x for x in new.read("p22-reference/stdout.log").splitlines() if x.startswith(b"dispatch=")]
        image = new.read("p22-reference/gs-webgpu.ppm")
        require(len(trace) == 169591 and len(b["runs"]) == 9, "P45 run inventory differs")
        for r,(group,arm,_) in zip(b["runs"],repeat_pgo_batch_order()):
            n = f"g{group}-{arm}"
            require(r["name"] == n and r["comparison_arm"] == arm and
                    r["comparison_group"] == group and r["returncode"] == 4 and
                    r["observed_equivalence"], "P45 run receipt differs")
            raw = new.read(n+"/report.json")
            report = json.loads(raw)
            actual = normalize(report)
            require(digest(raw) == r["report_sha256"] and report["vu1_worker"] == r["worker"] and
                    new.read(n+"/gs-webgpu.ppm") == image and digest(image) == r["image_sha256"] and
                    [x for x in new.read(n+"/stdout.log").splitlines() if x.startswith(b"dispatch=")] == trace and
                    reconcile_batched_worker(actual,expected,r,32) == r["batch_transport"] == TRANSPORT and
                    actual == expected, "P45 architecture differs")
        require(summarize_repeat_pgo_batch(b["runs"]) == b["comparison"], "P45 comparison differs")
        for opt in (0,3):
            require(new.read(f"booth-probe/run-O{opt}.log").strip() ==
                    b"4195072 row, 4194304 delta, 4194304 mul lanes exact", "P45 differential log differs")
        with zipfile.ZipFile(io.BytesIO(old.read("hot-vu1-ir.zip"))) as hot:
            require(hot.testzip() is None, "P44 nested CRC failure")
            original = hot.read("ir/program_52.ll")
        candidate = new.read("booth-signed-digit-inventory/ir/program_52.ll")
        obj = old.read("hot-native/program_52.obj")
        changed = new.read("booth-signed-digit-inventory/program_52.obj")
        require(digest(original) == a["inventory_sha256"]["ir/program_52.ll"] == PROGRAM_SHA and
                digest(obj) == a["inventory_sha256"]["program_52.obj"] and
                digest(candidate) == b["booth_build"]["candidate_inventory_sha256"]["ir/program_52.ll"] and
                digest(changed) == b["booth_build"]["candidate_inventory_sha256"]["program_52.obj"],
                "P44/P45 object or IR differs")
        return original, candidate, a["target_evidence"]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ("p44","p45","out"):
        p.add_argument("--"+n,type=Path,required=True)
    a = p.parse_args()
    a.out = a.out.resolve()
    archive_path = a.out.with_suffix(".zip")
    require(not a.out.exists() and not archive_path.exists(), "choose a fresh output directory")
    a.out.mkdir(parents=True)
    import os
    env = os.environ.copy()
    archived = []
    receipt = dict(schema="ps2-vu1-helper-microbenchmark-v1", diagnostic_only=True,
                   p44_sha256=P44_SHA,p45_sha256=P45_SHA,error=None)
    try:
        raw,signed,target = authenticate(a.p44,a.p45)
        ir,row,variants = build_variants(raw,signed)
        clang = shutil.which("clang",path=env.get("PATH"))
        require(clang, "clang must be on PATH")
        flags = ["-march=native","-Wno-override-module"]
        bench_driver = a.out/"benchmark.c"
        bench_driver.write_text(BENCH,encoding="ascii")
        archived.append(bench_driver)
        probe_driver = a.out/"probe.c"
        probe_driver.write_text(DRIVER,encoding="ascii")
        archived.append(probe_driver)
        first = a.out/"original.ll"
        first.write_text(benchmark_ir(ir,variants["original"],"original"),encoding="utf-8")
        target_log = a.out/"native-target.log"
        logged([clang,*flags,"-O3","-###","-c",first],target_log,env,archived)
        require(zen2_target_evidence(target_log.read_text(encoding="utf-8")) == target,
                "P46 native compiler target differs")
        receipt["compiler"] = subprocess.check_output([clang,"--version"],env=env,text=True)
        require("clang version 22.1.8" in receipt["compiler"], "P46 compiler differs from P45")
        objects = []
        for name,variant in variants.items():
            if name != "original":
                probe = a.out/(name+"-probe.ll")
                probe.write_text(differential_ir(ir,row,variant),encoding="utf-8")
                archived.append(probe)
                for opt in (0,3):
                    exe = a.out/f"{name}-probe-O{opt}.exe"
                    logged([clang,*flags,f"-O{opt}",probe,probe_driver,"-o",exe],
                           a.out/f"{name}-probe-O{opt}-build.log",env,archived)
                    log = a.out/f"{name}-probe-O{opt}-run.log"
                    logged([exe],log,env,archived)
                    require(log.read_bytes().strip() ==
                            b"4195072 row, 4194304 delta, 4194304 mul lanes exact", "P46 differential probe failed")
            src = a.out/(name+".ll")
            src.write_text(benchmark_ir(ir,variant,name),encoding="utf-8")
            obj = a.out/(name+".obj")
            asm = a.out/(name+".s")
            archived.append(src)
            logged([clang,*flags,"-O3","-c",src,"-o",obj],a.out/(name+"-build.log"),env,archived)
            logged([clang,*flags,"-O3","-S",src,"-o",asm],a.out/(name+"-assembly.log"),env,archived)
            archived.extend((obj,asm))
            objects.append(obj)
        exe = a.out/"benchmark.exe"
        logged([clang,"-O3",bench_driver,*objects,"-o",exe],a.out/"benchmark-build.log",env,archived)
        log = a.out/"benchmark.csv"
        logged([exe],log,env,archived)
        receipt["runs"] = parse_benchmark(log.read_text(encoding="ascii"))
        receipt["object_sha256"] = {x.name:sha(x) for x in objects}
        receipt["probe_lanes_per_variant_per_opt"] = 12583680
    except Exception as exc:
        receipt["error"] = str(exc)
    finally:
        path = a.out/"helper-benchmark.json"
        path.write_text(json.dumps(receipt,indent=2)+"\n",encoding="utf-8")
        archived.append(path)
        with zipfile.ZipFile(archive_path,"x",compression=zipfile.ZIP_DEFLATED) as z:
            for file in archived:
                if file.is_file():
                    z.write(file,file.relative_to(a.out).as_posix())
        print("P46 archive:",archive_path)
    if receipt["error"] is not None:
        print("P46 refused:",receipt["error"])
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
