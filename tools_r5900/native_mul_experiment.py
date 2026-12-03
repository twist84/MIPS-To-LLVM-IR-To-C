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
P12_SHA = "6f1c5feab6e7f24fbceafd69da4aa9e972b2f991091c0b73b906d71ec19c0f7f"
P13_SHA = "37e8ed2f2fa38bb12b306238acc818109ee36ebe730bd01f66043bfd201b21ca"
ARM = "native-mul"
ADD_ARM = "native-mul-add"
WIDE_ARM = "native-mul-wide"
WIDE_INDICES = (49, 28, 44, 46)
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


def read_p12_prior(path):
    from replay_ps2_patch_host_pgo import sha_bytes, trace_bytes
    require = outline.require
    require(outline.digest(path) == P12_SHA, "P12 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None and len(set(archive.namelist())) == len(archive.namelist()),
                "P12 CRC or duplicate entry")
        prior = json.loads(archive.read("relaxed-runtime.json"))
        require(prior["schema"] == "ps2-relaxed-runtime-matrix-v1" and prior["error"] is None and
                len(prior["runs"]) == 8 and len(prior["deterministic_runs"]) == 2 and
                len(prior["attribution_runs"]) == 2 and len(prior["functional_runs"]) == 4 and
                prior["eligible_arms"] == [ARM], "P12 matrix incomplete")
        require(sha_bytes(archive.read("host.profdata")) == prior["profile_sha256"], "P12 profile differs")
        for tag, receipt in prior["runners"].items():
            for name, expected in {"ee_game_runner.exe": receipt["sha256"], **receipt["dependencies"]}.items():
                require(sha_bytes(archive.read(f"runner-{tag}/{name}")) == expected, "P12 binary differs")
        all_rows = [prior["training"], *prior["runs"], *prior["deterministic_runs"],
                    *prior["attribution_runs"], *prior["functional_runs"]]
        for row in all_rows:
            folder = row.get("folder", "training") + "/"
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(sha_bytes(archive.read(folder + name)) == row[key], "P12 run file differs")
            require(trace_bytes(archive.read(folder + "stdout.log")) == row["trace"], "P12 trace differs")
            for field, frame in row.get("frames", {}).items():
                require(sha_bytes(archive.read(folder + f"frames/field-{int(field):08d}.ppm")) ==
                        frame["sha256"], "P12 intermediate frame differs")
            if row in prior["runs"] or row in prior["functional_runs"]:
                require(row["presentation"]["window_present_succeeded"] == row["fields"] and
                        row["presentation"]["skipped_window_fields"] == 0, "P12 presentation differs")
        ref = next(r for r in prior["deterministic_runs"] if r["arm"] == "field-join")
        require(ref["exact"] and ref["fields"] == 2508, "P12 accurate reference differs")
        inventory = prior["native_inventory"]
        candidate = prior["native_shortcut"]["inventory_sha256"]
        require(set(candidate) == set(inventory) and
                {name for name in inventory if inventory[name] != candidate[name]} == {outline.IR, outline.OBJ},
                "P12 modified unrelated inventory")
        for name in (outline.IR, outline.OBJ):
            require(sha_bytes(archive.read(f"inventory-{ARM}/{name}")) == candidate[name], "P12 candidate object or IR differs")
    return prior, ref


def read_p13_prior(path):
    from replay_ps2_patch_host_pgo import sha_bytes, trace_bytes
    require = outline.require
    require(outline.digest(path) == P13_SHA, "P13 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None and len(set(archive.namelist())) == len(archive.namelist()),
                "P13 CRC or duplicate entry")
        prior = json.loads(archive.read("relaxed-runtime.json"))
        require(prior["schema"] == "ps2-relaxed-runtime-matrix-v1" and prior["error"] is None and
                prior["p12_prior_sha256"] == P12_SHA and len(prior["runs"]) == 12 and
                len(prior["deterministic_runs"]) == 3 and len(prior["attribution_runs"]) == 3 and
                len(prior["functional_runs"]) == 6 and prior["eligible_arms"] == [ARM, ADD_ARM],
                "P13 matrix incomplete")
        require(sha_bytes(archive.read("host.profdata")) == prior["profile_sha256"], "P13 profile differs")
        for tag, receipt in prior["runners"].items():
            for name, expected in {"ee_game_runner.exe": receipt["sha256"], **receipt["dependencies"]}.items():
                require(sha_bytes(archive.read(f"runner-{tag}/{name}")) == expected, "P13 binary differs")
        for row in [prior["training"], *prior["runs"], *prior["deterministic_runs"],
                    *prior["attribution_runs"], *prior["functional_runs"]]:
            folder = row.get("folder", "training") + "/"
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(sha_bytes(archive.read(folder + name)) == row[key], "P13 run file differs")
            require(trace_bytes(archive.read(folder + "stdout.log")) == row["trace"], "P13 trace differs")
            require(json.loads(archive.read(folder + "report.json"))["dispatches"] == 40000000,
                    "P13 workload incomplete")
            for field, frame in row.get("frames", {}).items():
                require(sha_bytes(archive.read(folder + f"frames/field-{int(field):08d}.ppm")) ==
                        frame["sha256"], "P13 intermediate frame differs")
            if row in prior["runs"] or row in prior["functional_runs"]:
                require(row["presentation"]["window_present_succeeded"] == row["fields"] and
                        row["presentation"]["skipped_window_fields"] == 0, "P13 presentation differs")
        ref = next(r for r in prior["deterministic_runs"] if r["arm"] == "field-join")
        require(ref["exact"] and ref["fields"] == 2508, "P13 accurate reference differs")
        inventory = prior["native_inventory"]
        for arm in (ARM, ADD_ARM):
            receipt = prior["native_shortcut"]["candidates"][arm]
            candidate = receipt["inventory_sha256"]
            require(set(candidate) == set(inventory) and
                    {name for name in inventory if inventory[name] != candidate[name]} == {outline.IR, outline.OBJ},
                    "P13 modified unrelated inventory")
            for name in (outline.IR, outline.OBJ):
                require(sha_bytes(archive.read(f"inventory-{arm}/{name}")) == candidate[name],
                        "P13 candidate object or IR differs")
        require(prior["native_shortcut"]["candidates"][ARM]["retained_p12_object"],
                "P13 MUL object was not retained")
        profiles = json.loads(archive.read("attribution-field-join/report.json"))["vu1_aot"]["program_profiles"]
        ranked = sorted((row for row in profiles if row["library_index"] != 52 and row["native_pairs"] > 0),
                        key=lambda row: row["compiled_exclusive_ns"], reverse=True)
        require(tuple(row["library_index"] for row in ranked[:len(WIDE_INDICES)]) == WIDE_INDICES,
                "P13 wide target ranking differs")
    return prior, ref


def wide_ir(source):
    # A lifted helper can be present without any callers.
    if source.count("@vu_mul4(") <= 1:
        return None
    return transform(source)


def wide_coverage(folder, indices):
    report = json.loads((folder / "report.json").read_text(encoding="utf-8"))
    rows = [row for row in report["vu1_aot"]["program_profiles"]
            if row["library_index"] in indices and row["native_pairs"] > 0]
    outline.require({row["library_index"] for row in rows} == set(indices),
                    "P14 expanded native programs did not all execute")
    return rows


def prepare(native, inventory, native_prior, compiler, profdata, out, p12_prior=None, p13_prior=None):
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
    source = (native / outline.IR).read_text(encoding="utf-8")
    def symbols(obj):
        lines = subprocess.check_output([str(nm), "--defined-only", "--extern-only", str(obj)], text=True)
        return {line.split()[-1] for line in lines.splitlines()
                if line.split() and line.split()[-1].startswith("ee_vu1_")}
    expected = {f"ee_vu1_{suffix}_52" for suffix in ("aot_info", "aot_code", "program")}
    require(symbols(native / outline.OBJ) == expected, "original guest ABI differs")
    candidates, evidence = {}, {}
    require(p12_prior is None or p13_prior is None, "ambiguous prior arithmetic archive")
    arms = (ARM, WIDE_ARM) if p13_prior is not None else (ARM, ADD_ARM) if p12_prior is not None else (ARM,)
    for arm in arms:
        folder = out / ("inventory-" + arm)
        for name in inventory:
            dest = folder / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(native / name, dest)
        require(inventory_hashes(folder) == inventory, "candidate inventory copy differs")
        changed_indices = []
        skipped_indices = []
        if p12_prior is not None or p13_prior is not None:
            with zipfile.ZipFile(p13_prior if p13_prior is not None else p12_prior) as archive:
                prior = json.loads(archive.read("relaxed-runtime.json"))["native_shortcut"]
                retained = prior["candidates"][ARM]["inventory_sha256"] if p13_prior is not None else prior["inventory_sha256"]
                for name in (outline.IR, outline.OBJ):
                    raw = archive.read(f"inventory-{ARM}/{name}")
                    (folder / name).write_bytes(raw)
                    require(outline.digest(folder / name) == retained[name], "retained P12 artifact differs")
            require(inventory_hashes(folder) == retained, "retained P12 inventory differs")
            if arm == ADD_ARM:
                from vu1_native_add import transform as add
                (folder / outline.IR).write_text(add((folder / outline.IR).read_text(encoding="utf-8")),
                                               encoding="utf-8")
                outline.logged([clang, *flags, "-c", folder / outline.IR, "-o", folder / outline.OBJ],
                               audit / (arm + "-build.log"))
            if arm == WIDE_ARM:
                for index in WIDE_INDICES:
                    ir_name, obj_name = f"ir/program_{index}.ll", f"program_{index}.obj"
                    expected_symbols = {f"ee_vu1_{suffix}_{index}" for suffix in ("aot_info", "aot_code", "program")}
                    require(symbols(native / obj_name) == expected_symbols, "P14 original guest ABI differs")
                    rewritten = wide_ir((folder / ir_name).read_text(encoding="utf-8"))
                    if rewritten is None:
                        skipped_indices.append(index)
                        continue
                    (folder / ir_name).write_text(rewritten, encoding="utf-8")
                    outline.logged([clang, *flags, "-c", folder / ir_name, "-o", folder / obj_name],
                                   audit / f"wide-{index}-build.log")
                    require(symbols(folder / obj_name) == expected_symbols, "P14 candidate guest ABI differs")
                    changed_indices.append(index)
                require(bool(changed_indices), "P14 no additional vector MUL callers")
        else:
            (folder / outline.IR).write_text(transform(source), encoding="utf-8")
            outline.logged([clang, *flags, "-c", folder / outline.IR, "-o", folder / outline.OBJ],
                           audit / (arm + "-build.log"))
        outline.logged([clang, *flags, "-S", folder / outline.IR, "-o", audit / (arm + ".s")],
                       audit / (arm + "-assembly.log"))
        require(symbols(folder / outline.OBJ) == expected, "candidate guest ABI differs")
        actual = inventory_hashes(folder)
        extra_changes = {name for index in changed_indices
                         for name in (f"ir/program_{index}.ll", f"program_{index}.obj")}
        require(set(actual) == set(inventory) and
                {name for name in actual if actual[name] != inventory[name]} ==
                {outline.IR, outline.OBJ} | extra_changes, "candidate modified unrelated inventory")
        if arm == WIDE_ARM:
            require({name for name in actual if actual[name] != retained[name]} == extra_changes,
                    "P14 changed retained hot object or unrelated inventory")
        if arm == ADD_ARM:
            require({name for name in actual if actual[name] != retained[name]} == {outline.IR, outline.OBJ},
                    "combined candidate differs outside hot program")
        candidates[arm] = (folder, actual)
        evidence[arm] = {"candidate_object_bytes": (folder / outline.OBJ).stat().st_size,
                         "inventory_sha256": actual,
                         "retained_p12_object": (p12_prior is not None or p13_prior is not None) and arm == ARM}
        if p13_prior is not None:
            evidence[arm].update(retained_p13_mul_object=True,
                                 changed_indices=changed_indices, skipped_indices=skipped_indices)
    require(inventory_hashes(native) == inventory, "original native inventory changed")
    result = {"target": target, "flags": flags, "control_reproduction": reproduction,
              "control_object_bytes": (native / outline.OBJ).stat().st_size, "profiled": False}
    # Preserve P12 receipt compatibility.
    if p12_prior is None and p13_prior is None:
        result.update(evidence[ARM])
    else:
        result["candidates"] = evidence
    return candidates, result


def matrix(eligible, combined=False, wide=False):
    names = ["field-join", *eligible]
    outline.require(not (combined and wide), "ambiguous arithmetic matrix")
    allowed = {"field-join", ARM, WIDE_ARM} if wide else {"field-join", ARM, ADD_ARM} if combined else {"field-join", ARM}
    outline.require(len(set(names)) == len(names) and set(names) <= allowed, "invalid native arithmetic arms")
    # Rotate the three-arm order to avoid assigning a single fixed position
    # to the retained MUL control. Six runs per configuration are not needed
    # for this pilot: four rotations provide four matched repetitions.
    orders = ([names, names[::-1], names[1:] + names[:1], (names[1:] + names[:1])[::-1]]
              if combined or wide else [names, names[::-1], names, names[::-1]])
    for repeat, order in enumerate(orders, 1):
        for arm in order:
            yield "vu1-native-wide" if wide else "vu1-native-add" if combined else "vu1-native-mul", repeat, arm, True, 0, clock_flags("field-join", True)


def coverage(folder):
    report = json.loads((folder / "report.json").read_text(encoding="utf-8"))
    rows = [r for r in report["vu1_aot"]["program_profiles"]
            if r["library_index"] == 52 and r["pc"] == 0x730 and r["code_fnv1a64"] == CODE_HASH]
    outline.require(len(rows) == 1 and rows[0]["native_runs"] > 0 and rows[0]["native_pairs"] > 0,
                    "P12 targeted native VU1 program did not execute")
    return rows[0]
