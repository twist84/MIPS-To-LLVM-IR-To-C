#!/usr/bin/env python3
"""P6a: specialise native VU1 FMAC call sites without arithmetic changes."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

IR = "ir/program_52.ll"
OBJ = "program_52.obj"
IR_SHA = "49410c10243278034cd183524553e608cdb094b5ba5e8d72e67139425d509cc4"
OBJ_SHA = "905c14bda1585b287c2cb914f052dc455c40fa91a5099082afb6ba65e056044b"
NATIVE_SHA = "25e2e51ec670895c76c5ac6868b4952b5b22747f59319da4e33e394e361008f9"
P5_SHA = "07ec355f750428a138bf5f00b55102b99ad73e9e984c6be26893b5d9e40c7913"
ARMS = {"outline-mul": (2,), "outline-mac": (3, 4), "outline-all": (0, 1, 2, 3, 4)}
OPS = {0: 1, 1: 3, 2: 23, 3: 46, 4: 1}
RESULT = "{ <4 x i32>, <4 x i1>, <4 x i1>, <4 x i32> }"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def coff_reproduction(retained, rebuilt, expected_sha):
    """Compare standard AMD64 COFF objects, allowing only TimeDateStamp to differ."""
    require(hashlib.sha256(retained).hexdigest() == expected_sha,
            "retained control object identity differs")
    for data in (retained, rebuilt):
        require(len(data) >= 20 and data[:2] == b"\x64\x86" and
                int.from_bytes(data[2:4], "little") > 0 and data[16:18] == b"\x00\x00",
                "expected standard AMD64 COFF object")
    # IMAGE_FILE_HEADER.TimeDateStamp occupies precisely bytes 4 through 7.
    # Do not mask code, section headers, symbol tables or any other metadata.
    restored = rebuilt[:4] + retained[4:8] + rebuilt[8:]
    require(restored == retained, "control object reproduction differs outside COFF timestamp")
    return {"retained_sha256": expected_sha, "rebuilt_sha256": hashlib.sha256(rebuilt).hexdigest(),
            "restored_sha256": hashlib.sha256(restored).hexdigest(),
            "retained_timestamp": int.from_bytes(retained[4:8], "little"),
            "rebuilt_timestamp": int.from_bytes(rebuilt[4:8], "little"),
            "timestamp_only_difference": retained != rebuilt,
            "bytes": len(retained)}


def outline(ir, ops):
    require(bool(ops) and len(set(ops)) == len(ops) and set(ops) <= set(OPS),
            "invalid FMAC selection")
    matches = list(re.finditer(
        r"(?ms)^define internal [^\n]* @vu_fmac4\([^\n]*\) alwaysinline \{\n.*?^}", ir))
    require(len(matches) == 1 and "@vu_fmac4_op" not in ir, "unexpected FMAC definition")
    match = matches[0]
    header, body = match.group().split("\n", 1)
    require("i32 %op," in header and re.search(r"%op\b", body), "FMAC parameter missing")
    calls = re.findall(r"@vu_fmac4\(i32 ([^,]+),", ir)
    require(calls.count("%op") == 1 and all(c == "%op" or c in map(str, OPS) for c in calls)
            and ir.count("@vu_fmac4(") == len(calls), "unexpected FMAC caller")
    require({op: calls.count(str(op)) for op in OPS} == OPS, "FMAC call inventory differs")
    clones = [header.replace("@vu_fmac4(", f"@vu_fmac4_op{op}(")
              .replace("alwaysinline", "noinline") + "\n" + re.sub(r"%op\b", str(op), body)
              for op in ops]
    inserted = "\n\n" + "\n\n".join(clones)
    changed = ir[:match.end()] + inserted + ir[match.end():]
    for op in ops:
        changed = changed.replace(f"@vu_fmac4(i32 {op},", f"@vu_fmac4_op{op}(i32 {op},")
        require(changed.count(f"@vu_fmac4_op{op}(") == OPS[op] + 1, "FMAC rewrite count differs")
    restored = changed.replace(inserted, "", 1)
    for op in ops:
        restored = restored.replace(f"@vu_fmac4_op{op}(i32 {op},", f"@vu_fmac4(i32 {op},")
    require(restored == ir, "FMAC outlining changed unrelated IR")
    return changed


def transform(raw, arm):
    require(hashlib.sha256(raw).hexdigest() == IR_SHA, "accepted program 52 IR differs")
    require(arm in ARMS, "unknown FMAC outlining arm")
    result = outline(raw.decode("utf-8").replace("\r\n", "\n"), ARMS[arm])
    return (result.replace("\n", "\r\n") if b"\r\n" in raw else result).encode()


def probe_ir(raw):
    source = transform(raw, "outline-all").decode().replace("\r\n", "\n")
    source, separator, _ = source.partition("define dso_local hidden i32 @ee_vu1_program_52(")
    require(bool(separator), "missing program definition")
    wrapper = ["define i32 @compare_fmac(i32 %op, ptr %input) {", "entry:"]
    for index, name in enumerate(("acc", "a", "b", "latch")):
        wrapper += [f"  %{name}_ptr = getelementptr i32, ptr %input, i32 {index*4}",
                    f"  %{name}_raw = load <4 x i32>, ptr %{name}_ptr, align 4"]
    wrapper += ["  %latched = icmp ne <4 x i32> %latch_raw, zeroinitializer",
                "  switch i32 %op, label %invalid ["]
    wrapper += [f"    i32 {op}, label %op{op}" for op in OPS]
    wrapper += ["  ]", "invalid:", "  ret i32 0"]
    for op in OPS:
        wrapper += [f"op{op}:"]
        args = f"i32 {op}, <4 x i32> %acc_raw, <4 x i32> %a_raw, <4 x i32> %b_raw, <4 x i1> %latched"
        for suffix, name in (("a", "vu_fmac4"), ("b", f"vu_fmac4_op{op}")):
            wrapper += [f"  %{suffix}{op} = call {RESULT} @{name}({args})"]
        for i, ty in enumerate(("<4 x i32>", "<4 x i1>", "<4 x i1>", "<4 x i32>")):
            for suffix in ("a", "b"):
                wrapper += [f"  %{suffix}{op}_{i} = extractvalue {RESULT} %{suffix}{op}, {i}"]
            wrapper += [f"  %eq{op}_{i} = icmp eq {ty} %a{op}_{i}, %b{op}_{i}",
                        f"  %mask{op}_{i} = bitcast <4 x i1> %eq{op}_{i} to i4"]
        wrapper += [f"  %m{op}_0 = and i4 %mask{op}_0, %mask{op}_1",
                    f"  %m{op}_1 = and i4 %mask{op}_2, %mask{op}_3",
                    f"  %m{op}_2 = and i4 %m{op}_0, %m{op}_1",
                    f"  %ok{op} = icmp eq i4 %m{op}_2, -1",
                    f"  %ret{op} = zext i1 %ok{op} to i32", f"  ret i32 %ret{op}"]
    return source + "\n" + "\n".join(wrapper + ["}"]) + "\n"


DRIVER = """#include <stdint.h>
#include <stdio.h>
extern int compare_fmac(int op, const uint32_t *input);
static uint32_t next(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}
int main(void)
{
    const uint32_t edges[] = {0, 0x80000000u, 1, 0x007fffffu, 0x00800000u,
        0x3f800000u, 0xbf800000u, 0x7f7fffffu, 0x7f800000u, 0x7fffffffu, 0xffffffffu};
    uint32_t state = 0x71234567u;
    for (int op = 0; op < 5; ++op)
    {
        for (uint32_t n = 0; n < 250000u; ++n)
        {
            uint32_t input[16];
            for (uint32_t i = 0; i < 16; ++i)
            {
                uint32_t x = next(&state);
                input[i] = (n & 3u) == 0 ? edges[x % (sizeof(edges)/sizeof(edges[0]))] : x;
            }
            for (uint32_t i = 12; i < 16; ++i)
            {
                input[i] &= 1u;
            }
            if (!compare_fmac(op, input))
            {
                printf("mismatch op=%d case=%u\\n", op, n);
                return 1;
            }
        }
    }
    puts("1250000 FMAC vectors exact");
    return 0;
}
"""


def logged(command, path):
    with path.open("wb") as output:
        subprocess.run(list(map(str, command)), stdout=output, stderr=subprocess.STDOUT, check=True)


def assembly_metrics(text):
    start = re.search(r"(?m)^ee_vu1_program_52:", text)
    require(start is not None, "missing program 52 assembly")
    body = text[start.start():].split("# -- End function", 1)
    require(len(body) == 2, "missing program 52 assembly boundary")
    body = body[0]
    frames = re.findall(r"\.seh_stackalloc\s+(\d+)", body)
    require(len(frames) == 1, "missing Windows stack frame evidence")
    return {"instructions": len(re.findall(r"(?m)^[ \t]+[a-z][a-z0-9]+[ \t]+[^\n]+", body)),
            "rsp_operands": body.count("(%rsp)"), "spill_annotations": body.count("Spill"),
            "reload_annotations": body.count("Reload"), "stack_bytes": int(frames[0])}


def prior(path):
    from replay_ps2_patch_host_pgo import sha_bytes, trace_bytes
    require(digest(path) == P5_SHA, "P5 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None and len(set(archive.namelist())) == len(archive.namelist()),
                "P5 archive CRC or duplicate entry")
        data = json.loads(archive.read("relaxed-runtime.json"))
        require(data["schema"] == "ps2-relaxed-runtime-matrix-v1" and data["error"] is None
                and len(data["runs"]) == 8, "P5 matrix incomplete")
        for row in data["runs"]:
            folder = row["folder"] + "/"
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(sha_bytes(archive.read(folder + name)) == row[key], "P5 file hash differs")
            require(trace_bytes(archive.read(folder + "stdout.log")) == row["trace"], "P5 trace differs")
        controls = [r for r in data["runs"] if r["arm"] == "field-join"]
        require(len(controls) == 2 and all(r["fields"] == 2508 for r in controls)
                and controls[0]["raw_sha256"] == controls[1]["raw_sha256"], "P5 control differs")
    return data, controls[0]["raw_sha256"]


def prepare(native, inventory, native_prior, compiler, profdata, out):
    from vu1_clz_experiment import inventory_hashes, zen2_target_evidence
    require(digest(native_prior) == NATIVE_SHA, "accepted native archive differs")
    with zipfile.ZipFile(native_prior) as archive:
        receipt = json.loads(archive.read("host-pgo-replay.json"))
        original_asm = archive.read("native-program52.s")
    require(inventory == receipt["candidate_inventory_sha256"] and
            inventory[IR] == IR_SHA and inventory[OBJ] == OBJ_SHA, "P6 native inventory differs")
    require({"compiler": digest(compiler), "profdata": digest(profdata)} == receipt["tool_sha256"],
            "P6 toolchain differs from accepted native compilation")
    clang, nm, objdump = (compiler.with_name(name + ".exe") for name in ("clang", "llvm-nm", "llvm-objdump"))
    require(all(p.is_file() for p in (clang, nm, objdump)), "native inspection tools required")
    require(subprocess.check_output([str(clang), "--version"], text=True) == receipt["tool_versions"]["clang"],
            "native Clang version differs")
    flags = receipt["native_target_inventory"]["native_flags"]
    require(flags == ["-O3", "-Wno-override-module", "-march=native"], "native flags differ")
    audit = out / "native-audit"
    audit.mkdir()
    raw = (native / IR).read_bytes()
    require(hashlib.sha256(raw).hexdigest() == IR_SHA, "native IR differs")
    (audit / "accepted-control.s").write_bytes(original_asm)
    logged([clang, *flags, "-###", "-c", native / IR, "-o", audit / OBJ], audit / "native-target.log")
    target = zen2_target_evidence((audit / "native-target.log").read_text(encoding="utf-8"))
    logged([clang, *flags, "-c", native / IR, "-o", audit / OBJ], audit / "control-build.log")
    reproduction = coff_reproduction((native / OBJ).read_bytes(), (audit / OBJ).read_bytes(), OBJ_SHA)
    (audit / "control-reproduction.json").write_text(json.dumps(reproduction, indent=2) + "\n", encoding="utf-8")
    logged([objdump, "-d", audit / OBJ], audit / "control.disasm.txt")
    (audit / "probe.ll").write_text(probe_ir(raw), encoding="utf-8")
    (audit / "driver.c").write_text(DRIVER, encoding="utf-8")
    for opt in (0, 3):
        obj, exe = audit / f"probe-O{opt}.obj", audit / f"probe-O{opt}.exe"
        logged([clang, *flags[1:], f"-O{opt}", "-c", audit / "probe.ll", "-o", obj],
               audit / f"probe-O{opt}-compile.log")
        logged([clang, "-O2", audit / "driver.c", obj, "-o", exe], audit / f"probe-O{opt}-link.log")
        log = audit / f"probe-O{opt}-run.log"
        logged([exe], log)
        require(b"1250000 FMAC vectors exact" in log.read_bytes(), "FMAC native probe failed")

    def symbols(obj):
        output = subprocess.check_output([str(nm), "--defined-only", "--extern-only", str(obj)], text=True)
        return {line.split()[-1] for line in output.splitlines()
                if line.split() and line.split()[-1].startswith("ee_vu1_")}

    expected = {f"ee_vu1_{suffix}_52" for suffix in ("aot_info", "aot_code", "program")}
    require(symbols(native / OBJ) == expected, "control guest ABI differs")
    candidates, evidence = {}, {}
    for arm in ARMS:
        folder = out / ("inventory-" + arm)
        for name in inventory:
            target_file = folder / name
            target_file.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(native / name, target_file)
        require(inventory_hashes(folder) == inventory, "native inventory copy differs")
        (folder / IR).write_bytes(transform(raw, arm))
        logged([clang, *flags, "-c", folder / IR, "-o", folder / OBJ], audit / (arm + "-build.log"))
        logged([clang, *flags, "-S", folder / IR, "-o", audit / (arm + ".s")], audit / (arm + "-assembly.log"))
        logged([objdump, "-d", folder / OBJ], audit / (arm + ".disasm.txt"))
        require(symbols(folder / OBJ) == expected, "candidate guest ABI differs")
        actual = inventory_hashes(folder)
        require(set(actual) == set(inventory) and
                {name for name in actual if actual[name] != inventory[name]} == {IR, OBJ},
                "candidate modified unrelated inventory or did not change object")
        candidates[arm] = (folder, actual)
        evidence[arm] = {"inventory_sha256": actual, "object_bytes": (folder / OBJ).stat().st_size,
                         "assembly": assembly_metrics((audit / (arm + ".s")).read_text(encoding="utf-8"))}
    require(inventory_hashes(native) == inventory, "original native inventory changed")
    return candidates, {"target": target, "flags": flags, "control_reproduction": reproduction,
                        "probe_vectors_per_opt": 1250000,
                        "probe_optimisation_levels": [0, 3],
                        "control": {"object_bytes": (native / OBJ).stat().st_size,
                                    "assembly": assembly_metrics(original_asm.decode("utf-8"))},
                        "candidates": evidence}


def matrix(arms):
    names = ["field-join", *arms]
    field = {"PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN": "0", "PS2_VIF1_DETERMINISTIC_BATCH": "0",
             "PS2_IOP_IDLE_SERVICE_QUANTUM": "1"}
    for repeat, order in enumerate((names, list(reversed(names))), 1):
        for name in order:
            yield "vu1-outline", repeat, name, True, 0, field.copy()
