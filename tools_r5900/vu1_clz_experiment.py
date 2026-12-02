"""P39: exact leading-zero lowering experiment on the hottest retained VU1 IR."""
import concurrent.futures
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

from replay_ee_dedup_experiment import sha
from vu1_register_pilot import host_configuration, receipt, save_runner

P38_SHA = "229c284275d4ac4d806b1b7f315cd8ccea41b361aa361afd06e80a0160e6cf6e"
HELPER_SHA = "a2de47e73cb11de5c23b3906f8fc47d9f26de41cb4381bcfb8b8791d97035054"
CALLER_SHA = "da2a8314eb09eeab5e739bcde201d3a05b29692f04051005c77000d392989d1b"
PROGRAM_SHA = "49654ad6834c305852b84fc6e20344bbaca30800534f0e56cbb077e54d62657d"
DECL = "declare <4 x i32> @llvm.ctlz.v4i32(<4 x i32>, i1 immarg)"
CANDIDATE = """define internal <4 x i32> @vu_clz26_4(<4 x i32> %magnitude) alwaysinline {
entry:
  %leading = call <4 x i32> @llvm.ctlz.v4i32(<4 x i32> %magnitude, i1 false)
  ret <4 x i32> %leading
}"""


def require(condition, message):
    if not condition:
        raise ValueError(message)


def function(ir, name):
    matches = re.findall(r"(?ms)^define [^\n]*@" + re.escape(name) + r"\([^\n]*\n.*?^}", ir)
    require(len(matches) == 1, "unexpected helper definition: " + name)
    return matches[0]


def transform(raw):
    require(hashlib.sha256(raw).hexdigest() == PROGRAM_SHA, "P38 program52 identity differs")
    ir = raw.decode("utf-8").replace("\r\n", "\n")
    old = function(ir, "vu_clz26_4")
    caller = function(ir, "vu_add4")
    require(hashlib.sha256(old.encode()).hexdigest() == HELPER_SHA and
            hashlib.sha256(caller.encode()).hexdigest() == CALLER_SHA,
            "leading-zero helper or bounded caller differs")
    require(ir.count("@vu_clz26_4(") == 2 and ir.count("@llvm.ctlz.v4i32") == 0,
            "unexpected helper call sites or existing intrinsic")
    require("%leading = call <4 x i32> @vu_clz26_4(<4 x i32> %magnitude)" in caller,
            "bounded caller missing")
    changed = ir.replace(old, CANDIDATE, 1) + "\n" + DECL + "\n"
    require(function(changed, "vu_add4") == caller, "caller modified")
    if b"\r\n" in raw:
        changed = changed.replace("\n", "\r\n")
    return changed.encode(), old


def inventory_hashes(directory):
    return {x.relative_to(directory).as_posix(): sha(x)
            for x in directory.rglob("*") if x.is_file()}


def logged(command, path, env, archived):
    archived.append(path)
    with path.open("wb") as output:
        subprocess.run(list(map(str, command)), env=env, stdout=output,
                       stderr=subprocess.STDOUT, check=True)


def exhaustive_probe(clang, flags, old, directory, env, archived):
    directory.mkdir()
    ir = directory / "compare.ll"
    driver = directory / "driver.c"
    candidate = CANDIDATE.replace("@vu_clz26_4(", "@vu_clz26_4_candidate(", 1)
    ir.write_text(old + "\n" + candidate + """
define i32 @compare_clz(ptr %input) {
  %v = load <4 x i32>, ptr %input, align 4
  %a = call <4 x i32> @vu_clz26_4(<4 x i32> %v)
  %b = call <4 x i32> @vu_clz26_4_candidate(<4 x i32> %v)
  %eq = icmp eq <4 x i32> %a, %b
  %mask = bitcast <4 x i1> %eq to i4
  %ok = icmp eq i4 %mask, -1
  %ret = zext i1 %ok to i32
  ret i32 %ret
}
declare <4 x i32> @llvm.umax.v4i32(<4 x i32>, <4 x i32>)
declare <4 x i32> @llvm.umin.v4i32(<4 x i32>, <4 x i32>)
""" + DECL + "\n", encoding="utf-8")
    driver.write_text("""#include <stdint.h>
#include <stdio.h>
extern int compare_clz(const uint32_t* input);
int main(void)
{
    for (uint32_t i = 0; i < (1u << 26); i += 4u)
    {
        uint32_t input[4] = {i, i + 1u, i + 2u, i + 3u};
        if (!compare_clz(input))
        {
            printf("mismatch at %u\\n", (unsigned)i);
            return 1;
        }
    }
    puts("67108864 magnitudes exact");
    return 0;
}
""", encoding="utf-8")
    archived.extend((ir, driver))
    common = [flag for flag in flags if not re.fullmatch(r"-O(?:[0-3szg]|fast)", flag)]
    for opt in (0, 3):
        obj = directory / f"compare-O{opt}.obj"
        exe = directory / f"compare-O{opt}.exe"
        logged([clang, *common, f"-O{opt}", "-c", ir, "-o", obj],
               directory / f"compile-O{opt}.log", env, archived)
        logged([clang, "-O2", driver, obj, "-o", exe],
               directory / f"link-O{opt}.log", env, archived)
        log = directory / f"run-O{opt}.log"
        logged([exe], log, env, archived)
        require(b"67108864 magnitudes exact" in log.read_bytes(), "exhaustive CLZ probe did not finish")
    asm = directory / "compare-O3.s"
    logged([clang, *common, "-O3", "-S", ir, "-o", asm],
           directory / "assembly.log", env, archived)
    archived.append(asm)
    return {"magnitudes_per_opt": 1 << 26, "optimization_levels": [0, 3],
            "packed_lzcnt_in_probe": "vplzcntd" in asm.read_text(encoding="utf-8").lower()}


def zen2_target_evidence(driver_output):
    """Require native detection to agree with the Ryzen 5 3600 test host."""
    cpu = re.findall(r'"-target-cpu"\s+"([^"]+)"', driver_output)
    features = re.findall(r'"-target-feature"\s+"([^"]+)"', driver_output)
    require(cpu == ["znver2"] and "+avx2" in features and
            not any(feature.startswith("+avx512") for feature in features),
            "native compiler target does not match Ryzen Zen 2")
    return {"cpu": cpu[0], "features": features}


def native_target_inventory(clang, flags, inventory, frozen, candidate_dir, a, env, archived):
    require(flags == ["-O3", "-Wno-override-module"], "P40 generic compiler flags differ")
    objects = [f"program_{i}.obj" for i in range(55)]
    require(set(objects) == {k for k in frozen if re.fullmatch(r"program_\d+\.obj", k)},
            "P40 program object inventory differs")
    native_flags = [*flags, "-march=native"]
    source_names = [f"ir/program_{i}.ll" for i in range(55)]
    for name in source_names:
        ir = (inventory / name).read_text(encoding="utf-8")
        require(not re.search(r'"target-(?:cpu|features)"', ir),
                "per-function CPU override: " + name)
    logs = a.out / "native-object-logs"
    logs.mkdir()
    target_log = a.out / "native-target.log"
    logged([clang, *native_flags, "-###", "-c", candidate_dir / source_names[52],
            "-o", candidate_dir / objects[52]], target_log, env, archived)
    target = target_log.read_text(encoding="utf-8", errors="replace")
    target_evidence = zen2_target_evidence(target)
    nm = clang.with_name("llvm-nm.exe")
    require(nm.is_file(), "llvm-nm required for native object ABI evidence")

    def guest_symbols(obj):
        raw = subprocess.check_output([str(nm), "--defined-only", "--extern-only", str(obj)],
                                      env=env, stderr=subprocess.STDOUT).decode("utf-8", errors="replace")
        return {line.split()[-1] for line in raw.splitlines()
                if line.split() and line.split()[-1].startswith("ee_vu1_")}

    def compile_one(index):
        name, ir_name = objects[index], source_names[index]
        log = logs / (name + ".log")
        with log.open("wb") as output:
            subprocess.run(list(map(str, [clang, *native_flags, "-c", candidate_dir / ir_name,
                                          "-o", candidate_dir / name])),
                           env=env, stdout=output, stderr=subprocess.STDOUT, check=True)
        expected = {f"ee_vu1_{suffix}_{index}" for suffix in ("aot_info", "aot_code", "program")}
        before, after = guest_symbols(inventory / name), guest_symbols(candidate_dir / name)
        require(before == after == expected, "native object guest symbol ABI differs: " + name)
        return {"object": name, "ir": ir_name, "guest_symbols": sorted(after),
                "original_bytes": (inventory / name).stat().st_size,
                "native_bytes": (candidate_dir / name).stat().st_size}

    archived.extend(logs / (name + ".log") for name in objects)
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
        rows = list(pool.map(compile_one, range(55)))
    actual = inventory_hashes(candidate_dir)
    changed = {k for k in frozen if frozen[k] != actual[k]}
    require(set(actual) == set(frozen) and bool(changed) and changed <= set(objects),
            "native build changed files outside program objects or changed nothing")
    asm = a.out / "native-program52.s"
    logged([clang, *native_flags, "-S", candidate_dir / source_names[52], "-o", asm],
           a.out / "native-assembly.log", env, archived)
    archived.append(asm)
    return actual, {"original_flags": flags, "native_flags": native_flags,
                    "target_evidence": target_evidence,
                    "compiled_objects": len(rows), "changed_objects": sorted(changed),
                    "unchanged_files": len(frozen) - len(changed), "programs": rows}


def prepare(a, root, env, inventory, frozen, p36, dependencies, archived, summary, *, native_target=False, shift_target=None, booth_signed_digit=False):
    """Change one guest object, relink identical host PGO objects in isolation."""
    source = root / "r5900"
    pin = subprocess.check_output(["git", "-C", str(source), "rev-parse", "HEAD"], text=True).strip()
    require(pin == "ec08080e13040aad5a8efc68024237551449e44c", "P39 R5900 pin differs")
    subprocess.run(["git", "-C", str(source), "diff", "--quiet", "HEAD", "--"], check=True)
    require(not booth_signed_digit or shift_target is not None, "P45 requires native target")
    label = "booth-signed-digit" if booth_signed_digit else "alignment-shift" if shift_target is not None else "native-target" if native_target else "clz"
    isolated = a.out / ("host-" + label + "-build")
    config, original_receipt = host_configuration(root, a.build_dir, isolated)
    original = receipt(original_receipt)
    packed = json.loads((inventory / "p5t-inventory.json").read_bytes())
    require(sha(original_receipt) == packed["control_receipt_sha256"] and
            original["table_sha256"] == packed["table_sha256"] == frozen["table.obj"],
            "original compiler/registration receipt differs")
    compilers = [arg.split("=", 1)[1] for arg in config if arg.startswith("-DCMAKE_CXX_COMPILER=")]
    require(len(compilers) == 1, "explicit Clang compiler required")
    cxx = Path(compilers[0]).resolve()
    clang = cxx.with_name("clang.exe")
    require(subprocess.check_output([str(clang), "--version"], text=True) == original["compiler"],
            "guest compiler differs from retained inventory")
    require(subprocess.check_output([str(cxx), "--version"], env=env, stderr=subprocess.STDOUT)
            .decode("utf-8", errors="replace") == p36["matched_host_pgo"]["tool_versions"]["clang"],
            "host compiler differs from P36")
    flags = list(original["compiler_flags"])
    require(not any("profile" in flag or "lto" in flag for flag in flags), "unexpected guest build flags")
    if shift_target is not None:
        from vu1_alignment_shift import transform_shift, test_shift
        require(inventory_hashes(inventory) == frozen, "P43 native inventory differs")
        require(flags == shift_target["original_flags"] and
                shift_target["native_flags"] == [*flags, "-march=native"], "P43 compiler flags differ")
        flags = list(shift_target["native_flags"])
        ir_name, object_name = "ir/program_52.ll", "program_52.obj"
        target_log = a.out / "alignment-target.log"
        logged([clang, *flags, "-###", "-c", inventory / ir_name, "-o", a.out / object_name],
               target_log, env, archived)
        target = zen2_target_evidence(target_log.read_text(encoding="utf-8", errors="replace"))
        require(target == shift_target["target_evidence"], "P43 native target differs from P40")
        if booth_signed_digit:
            from vu1_booth_signed_digit import transform_booth, test_booth
            candidate, original_ir, old, new = transform_booth((inventory / ir_name).read_bytes())
            summary["booth_probe"] = test_booth(clang, flags, original_ir, old, new,
                                                a.out / "booth-probe", env, archived)
        else:
            candidate, old, new, clz = transform_shift((inventory / ir_name).read_bytes())
            summary["alignment_probe"] = test_shift(clang, flags, old, new, clz,
                                                    a.out / "alignment-probe", env, archived)
        candidate_dir = a.out / (label + "-inventory")
        shutil.copytree(inventory, candidate_dir)
        (candidate_dir / ir_name).write_bytes(candidate)
        logged([clang, *flags, "-c", candidate_dir / ir_name, "-o", candidate_dir / object_name],
               a.out / (label + "-object-build.log"), env, archived)
        asm = a.out / (label + "-program52.s")
        logged([clang, *flags, "-S", candidate_dir / ir_name, "-o", asm],
               a.out / (label + "-assembly.log"), env, archived)
        archived.append(asm)
        if booth_signed_digit:
            objdump = cxx.with_name("llvm-objdump.exe")
            disassembly = a.out / "booth-program52.disasm.txt"
            logged([objdump, "-d", candidate_dir / object_name], disassembly, env, archived)
            require("ee_vu1_program_52" in disassembly.read_text(encoding="utf-8", errors="replace"),
                    "P45 candidate entry missing from disassembly")
            archived.append(candidate_dir / object_name)
        else:
            require("vpsrlvd" in asm.read_text(encoding="utf-8").lower(), "P43 packed shifts not emitted")
        actual = inventory_hashes(candidate_dir)
        require(set(actual) == set(frozen) and
                {k for k in frozen if frozen[k] != actual[k]} == {ir_name, object_name},
                "P43 candidate changed other files or object unchanged")
        archived.append(candidate_dir / ir_name)
        summary["booth_inventory" if booth_signed_digit else "alignment_inventory"] = {"changed": {k: {"before": frozen[k], "after": actual[k]}
                                                       for k in (ir_name, object_name)},
                                         "unchanged_files": len(frozen) - 2, "compiler_flags": flags,
                                         "target_evidence": target, "control_inventory_sha256": frozen}
    elif native_target:
        candidate_dir = a.out / "native-target-inventory"
        shutil.copytree(inventory, candidate_dir)
        actual, summary["native_target_inventory"] = native_target_inventory(
            clang, flags, inventory, frozen, candidate_dir, a, env, archived)
    else:
        ir_name, object_name = "ir/program_52.ll", "program_52.obj"
        raw = (inventory / ir_name).read_bytes()
        candidate, old = transform(raw)
        summary["clz_probe"] = exhaustive_probe(clang, flags, old, a.out / "clz-probe", env, archived)
        candidate_dir = a.out / "clz-candidate-inventory"
        shutil.copytree(inventory, candidate_dir)
        (candidate_dir / ir_name).write_bytes(candidate)
        logged([clang, *flags, "-c", candidate_dir / ir_name, "-o", candidate_dir / object_name],
               a.out / "clz-object-build.log", env, archived)
        actual = inventory_hashes(candidate_dir)
        require(set(actual) == set(frozen) and
                {k for k in frozen if frozen[k] != actual[k]} == {ir_name, object_name},
                "candidate did not change exactly one IR/object pair")
        archived.append(candidate_dir / ir_name)
        summary["clz_inventory"] = {"changed": {k: {"before": frozen[k], "after": actual[k]}
                                               for k in (ir_name, object_name)},
                                    "unchanged_files": len(frozen) - 2, "compiler_flags": flags}
    profile = a.out / "p36-training.profdata"
    with zipfile.ZipFile(a.repeat_combined_pgo_prior) as archive:
        profile.write_bytes(archive.read("host-pgo-profile/training.profdata"))
    require(sha(profile) == p36["matched_host_pgo"]["profile_sha256"]["merged"], "P36 profile differs")
    archived.append(profile)
    config += ["-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF",
               "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=OFF",
               "-DEE_HOST_RUNTIME_IPO=ON", "-DEE_HOST_RUNTIME_PGO=USE",
               "-DEE_HOST_RUNTIME_PGO_DATA=" + str(profile)]

    def build(label, directory):
        logged([*config, "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(directory / "vu1-objects.cmake")],
               a.out / (label + "-configure.log"), env, archived)
        logged(["cmake", "--build", isolated, "--config", "Release", "--target", "ee_game_runner",
                "--parallel", a.jobs, "--verbose"], a.out / (label + "-build.log"), env, archived)
        runner = save_runner(isolated, a.out / ("runner-" + label))
        require({x.name: sha(x) for x in runner.parent.glob("*.dll")} == dependencies,
                "CLZ runner dependencies differ")
        return runner

    control = build(label + "-control", inventory)
    log = (a.out / (label + "-control-build.log")).read_bytes()
    require(b"-fprofile-instr-use=" in log and b"-flto=thin" in log and
            b"-fprofile-instr-generate" not in log, "P39 host PGO flags differ")
    host_before = {x.relative_to(isolated).as_posix(): sha(x)
                   for x in isolated.rglob("*.obj") if x.is_file()}
    require(bool(host_before), "missing host object identity evidence")
    changed = build(label + "-candidate", candidate_dir)
    host_after = {x.relative_to(isolated).as_posix(): sha(x)
                  for x in isolated.rglob("*.obj") if x.is_file()}
    require(host_before == host_after, "candidate relink changed host objects")
    require(sha(control) != sha(changed), "candidate runner unchanged")
    require(inventory_hashes(candidate_dir) == actual and inventory_hashes(inventory) == frozen,
            "guest inventory changed during isolated build")
    summary["booth_build" if booth_signed_digit else "alignment_build" if shift_target is not None else
            "native_target_build" if native_target else "clz_build"] = {"control_sha256": sha(control), "candidate_sha256": sha(changed),
                            "host_objects_unchanged": len(host_before), "profile_sha256": sha(profile),
                            "candidate_inventory_sha256": actual, "r5900_sha": pin}
    return control, changed, candidate_dir, profile
