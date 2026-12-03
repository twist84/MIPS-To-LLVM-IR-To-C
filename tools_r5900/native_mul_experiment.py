#!/usr/bin/env python3
"""P12: isolated native SIMD multiply pilot in the authenticated hottest VU1 program."""
import json
import shutil
import subprocess
import zipfile

import vu1_fmac_outline as outline
from vu1_shortcut import transform
from spu2_phase_experiment import flags as clock_flags

P11_SHA = "3314c5a349ebae09e6758424266eb9b6e1bcbba16ef2c568f2fe0ef3c83d14f5"
ARM = "native-mul"
CODE_HASH = "80e18246ed4922d9"


def read_prior(path):
    from replay_ps2_patch_host_pgo import sha_bytes, trace_bytes
    outline.require(outline.digest(path) == P11_SHA, "P11 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        outline.require(archive.testzip() is None and len(set(archive.namelist())) == len(archive.namelist()),
                        "P11 CRC or duplicate entry")
        prior = json.loads(archive.read("relaxed-runtime.json"))
        outline.require(prior["schema"] == "ps2-relaxed-runtime-matrix-v1" and prior["error"] is None and
                        len(prior["runs"]) == 6 and len(prior["deterministic_runs"]) == 3 and
                        len(prior["attribution_runs"]) == 3 and
                        all(r["exact"] for r in prior["deterministic_runs"]), "P11 matrix incomplete")
        outline.require(sha_bytes(archive.read("host.profdata")) == prior["profile_sha256"], "P11 profile differs")
        for tag, receipt in prior["runners"].items():
            for name, expected in {"ee_game_runner.exe": receipt["sha256"], **receipt["dependencies"]}.items():
                outline.require(sha_bytes(archive.read(f"runner-{tag}/{name}")) == expected, "P11 binary differs")
        for row in [*prior["runs"], *prior["deterministic_runs"], *prior["attribution_runs"]]:
            folder = row["folder"] + "/"
            for filename, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                                  ("gs-webgpu-display.ppm", "display_sha256")):
                outline.require(sha_bytes(archive.read(folder + filename)) == row[key], "P11 run file differs")
            outline.require(trace_bytes(archive.read(folder + "stdout.log")) == row["trace"], "P11 trace differs")
        ref = next(r for r in prior["deterministic_runs"] if r["arm"] == "field-join")
        controls = [r for r in prior["runs"] if r["arm"] == "field-join"]
        outline.require(len(controls) == 2 and all(r["fields"] == ref["fields"] == 2508 and
                        r["raw_sha256"] == ref["raw_sha256"] for r in controls), "P11 controls differ")
    return prior, ref


def prepare(native, inventory, native_prior, compiler, profdata, out):
    from vu1_clz_experiment import inventory_hashes, zen2_target_evidence
    require = outline.require
    require(outline.digest(native_prior) == outline.NATIVE_SHA, "accepted native archive differs")
    with zipfile.ZipFile(native_prior) as archive:
        receipt = json.loads(archive.read("host-pgo-replay.json"))
    require(inventory == receipt["candidate_inventory_sha256"] and inventory[outline.IR] == outline.IR_SHA and
            inventory[outline.OBJ] == outline.OBJ_SHA, "P12 accepted native inventory differs")
    require({"compiler": outline.digest(compiler), "profdata": outline.digest(profdata)} == receipt["tool_sha256"],
            "P12 toolchain differs")
    clang, nm = (compiler.with_name(name + ".exe") for name in ("clang", "llvm-nm"))
    require(subprocess.check_output([str(clang), "--version"], text=True) == receipt["tool_versions"]["clang"],
            "P12 Clang version differs")
    flags = receipt["native_target_inventory"]["native_flags"]
    require(flags == ["-O3", "-Wno-override-module", "-march=native"], "native flags differ")
    audit = out / "native-audit"
    audit.mkdir()
    outline.logged([clang, *flags, "-###", "-c", native / outline.IR, "-o", audit / outline.OBJ],
                   audit / "native-target.log")
    target = zen2_target_evidence((audit / "native-target.log").read_text(encoding="utf-8"))
    outline.logged([clang, *flags, "-c", native / outline.IR, "-o", audit / outline.OBJ], audit / "control-build.log")
    reproduction = outline.coff_reproduction((native / outline.OBJ).read_bytes(),
                                              (audit / outline.OBJ).read_bytes(), outline.OBJ_SHA)
    folder = out / ("inventory-" + ARM)
    for name in inventory:
        dest = folder / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(native / name, dest)
    require(inventory_hashes(folder) == inventory, "P12 inventory copy differs")
    source = (native / outline.IR).read_text(encoding="utf-8")
    (folder / outline.IR).write_text(transform(source), encoding="utf-8")
    outline.logged([clang, *flags, "-c", folder / outline.IR, "-o", folder / outline.OBJ], audit / "native-mul-build.log")
    outline.logged([clang, *flags, "-S", folder / outline.IR, "-o", audit / "native-mul.s"], audit / "assembly.log")
    def symbols(obj):
        lines = subprocess.check_output([str(nm), "--defined-only", "--extern-only", str(obj)], text=True)
        return {line.split()[-1] for line in lines.splitlines()
                if line.split() and line.split()[-1].startswith("ee_vu1_")}
    expected = {f"ee_vu1_{suffix}_52" for suffix in ("aot_info", "aot_code", "program")}
    require(symbols(native / outline.OBJ) == symbols(folder / outline.OBJ) == expected, "P12 guest ABI differs")
    actual = inventory_hashes(folder)
    require(set(actual) == set(inventory) and {name for name in actual if actual[name] != inventory[name]} ==
            {outline.IR, outline.OBJ} and inventory_hashes(native) == inventory, "P12 modified unrelated inventory")
    return {ARM: (folder, actual)}, {"target": target, "flags": flags, "control_reproduction": reproduction,
                                     "control_object_bytes": (native / outline.OBJ).stat().st_size,
                                     "candidate_object_bytes": (folder / outline.OBJ).stat().st_size,
                                     "inventory_sha256": actual, "profiled": False}


def matrix(eligible):
    names = ["field-join", *eligible]
    outline.require(len(set(names)) == len(names) and set(names) <= {"field-join", ARM}, "invalid P12 arms")
    for repeat in range(1, 5):
        for arm in names if repeat % 2 else reversed(names):
            yield "vu1-native-mul", repeat, arm, True, 0, clock_flags("field-join", True)


def coverage(folder):
    report = json.loads((folder / "report.json").read_text(encoding="utf-8"))
    rows = [r for r in report["vu1_aot"]["program_profiles"]
            if r["library_index"] == 52 and r["pc"] == 0x730 and r["code_fnv1a64"] == CODE_HASH]
    outline.require(len(rows) == 1 and rows[0]["native_runs"] > 0 and rows[0]["native_pairs"] > 0,
                    "P12 targeted native VU1 program did not execute")
    return rows[0]
