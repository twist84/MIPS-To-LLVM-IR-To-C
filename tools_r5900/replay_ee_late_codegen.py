#!/usr/bin/env python3
"""P35: matched guest code-generation level ablation on the late EE corpus."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import io
import json
import os
from pathlib import Path
import subprocess
import zipfile

import ee_late_ir_layout as passes
import ee_replay_targets as targets
import ee_transfer_replay as feedback
import link_native_objects as link
import replay_ee_entry_timing as timing
import replay_ee_offline as offline
from replay_ee_gpr_canonical import P32_SHA, P32_SOURCE, restore_p32, select_sources
from replay_ee_late_ir_layout import P33_SHA, verify_p33
from replay_ps2_patch_host_pgo import git_identity

P34_SHA = "eefcabde572cabf565377a5b4d5b8279ee0b5e31c226d0f5d730e95da8dba044"
P34_SOURCE = {"parent": "f2fc961fcee7753015a9f3a3fa0f656dd97068a5",
              "r5900": P32_SOURCE["r5900"]}
POLICIES = {"control-O3": ("-O3",), "O2": ("-O2",), "Os": ("-Os",),
            "Oz": ("-Oz",), "O3-no-vector": ("-O3", "-fno-vectorize", "-fno-slp-vectorize")}
ARMS = tuple(POLICIES)
BASE_FLAGS = ("-target", "x86_64-pc-windows-msvc", "-Wno-override-module", "-march=znver2")
require, digest = feedback.require, feedback.digest


def compile_flags(arm):
    return [*BASE_FLAGS, *POLICIES[arm]]


def verify_p34(path, current):
    require(digest(path) == P34_SHA, "P34 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        require(len(names) == len(set(names)) == 294 and archive.testzip() is None,
                "P34 archive integrity differs")
        report = json.loads(archive.read("ee-late-ir-layout.json"))
        require(report["schema"] == "ee-late-ir-layout-v1" and
                report["source"] == P34_SOURCE and report["error"] is None and
                report["active_arms"] == ["control-O3", "quiet-layout", "slow-layout"] and
                report["skipped_identical_arms"] == ["forward-phi"] and
                len(report["rows"]) == 72 and len(report["gate_rows"]) == 24 and
                len(report["retail_rows"]) == 8 and
                all(r["all_repetitions_exact"] and r["repetitions"] == 64 for r in report["rows"]) and
                all(r["exact"] == 1 and r["callbacks"] == 0 and
                    all(r[k] == 1 for k in targets.EQUALITY)
                    for r in report["gate_rows"] + report["retail_rows"]) and
                all(report[k] == current[k] for k in
                    ("p20_sha256", "p30_sha256", "p31_sha256", "p32_sha256", "p33_sha256",
                     "corpus_receipt_sha256", "fixture_sha256", "owner_modules",
                     "compiler_sha256", "guest_compile_flags")),
                "P34 provenance, corpus, or compiler differs")
        require(set(report["objects"]) == set(current["owner_modules"]) and
                all(report["control_reproduction"].values()), "P34 owner/control inventory differs")
        for owner, identities in report["objects"].items():
            name = f"sub_0x{int(owner, 16):x}_0x{int(owner, 16):x}"
            require(targets.sha(archive.read(f"original/{name}.ll")) ==
                    current["owner_modules"][owner], "P34 source differs")
            control = archive.read(f"control-O3/{name}.obj")
            for arm, identity in identities.items():
                raw = archive.read(f"{arm}/{name}.obj")
                require(len(raw) == identity["bytes"] and targets.sha(raw) == identity["sha256"],
                        "P34 object differs")
                if arm == "forward-phi":
                    require(passes.identical_coff(control, raw), "P34 forwarding equivalence differs")
        for arm, identity in report["libraries"].items():
            raw = archive.read(f"{arm}/game-translated.dll")
            require(len(raw) == identity["bytes"] and targets.sha(raw) == identity["sha256"],
                    "P34 library differs")
        for row in report["rows"]:
            name = f"round-{row['round']}-{row['arm']}-{row['entry']:08x}"
            stdout, stderr = archive.read(name + ".stdout"), archive.read(name + ".stderr")
            require(targets.sha(stdout) == row["stdout_sha256"] and not stderr and
                    targets.sha(stderr) == row["stderr_sha256"], "P34 raw timing receipt differs")
            case = row["traced_receipt"]
            parsed = timing.parse_measurement(stdout, case, 64)
            require(all(row[key] == value for key, value in parsed.items()) and
                    row["library_sha256"] == report["libraries"][row["arm"]]["sha256"],
                    "P34 timing receipt differs")
        require(targets.sha(archive.read("ee_offline_replay.exe")) ==
                current["fixture_sha256"], "P34 fixture differs")
    return report


def matrix(cases, rounds, arms):
    for repeat in range(rounds):
        for index, case in enumerate(cases):
            offset = (repeat + index) % len(arms)
            for arm in arms[offset:] + arms[:offset]:
                yield repeat + 1, arm, case


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p20-prior", "p30-prior", "p31-prior", "p32-prior", "p33-prior", "p34-prior", "retail-dll", "clang", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--repetitions", type=int, default=64)
    args = parser.parse_args()
    report = {"schema": "ee-late-codegen-v1", "error": None, "rows": [],
              "retail_rows": [], "performance_accepted": False, "diagnostic_only": True}
    created = False
    try:
        require(os.name == "nt" and 1 <= args.jobs <= 32 and
                16 <= args.repetitions <= 4096, "invalid Windows replay options")
        for key, value in vars(args).items():
            if isinstance(value, Path):
                setattr(args, key, value.resolve(strict=key != "out"))
        require(not Path(str(args.out) + ".zip").exists(), "use a fresh output")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        root = Path(__file__).resolve().parents[1]
        source = git_identity(root)
        require(source["r5900"] == P32_SOURCE["r5900"], "P35 runtime pin differs")
        report.update(source=source, p20_sha256=feedback.P20_SHA, p30_sha256=targets.P30_SHA,
                      p31_sha256=targets.P31_SHA, p32_sha256=P32_SHA, p33_sha256=P33_SHA, p34_sha256=P34_SHA,
                      repetitions=args.repetitions, rounds=3)
        p20, reference = feedback.read_prior(args.p20_prior)
        previous = targets.read_p31(args.p31_prior, p20)
        receipt, corpus, fixture = restore_p32(args.p32_prior, args.out, p20, reference, previous)
        metadata, functions, originals = select_sources(args.p30_prior, args.out, p20)
        report["corpus_receipt_sha256"] = corpus["receipt_sha256"]
        report["fixture_sha256"] = digest(fixture)
        report["owner_modules"] = {f"{o:08x}": digest(p) for o, p in originals.items()}
        retail_hash = receipt["library_sha256"]["projected"]
        require(digest(args.retail_dll) == retail_hash, "retail PGO DLL differs")
        for case in corpus["captures"]:
            name = f"entry-{case['entry']:08x}"
            report["retail_rows"].append(offline.run_fixture(fixture, args.retail_dll,
                args.out / "corpus" / name, case, args.out / ("retail-" + name)))
        clang, cxx = args.clang, args.clang.with_name("clang++.exe")
        report["compiler_sha256"] = {p.name: digest(p) for p in (clang, cxx)}
        report["compiler_version"] = subprocess.check_output([str(clang), "--version"], text=True)
        flags = ["-target", "x86_64-pc-windows-msvc", "-Wno-override-module", "-march=znver2", "-O3"]
        report["guest_compile_flags"] = flags
        verify_p33(args.p33_prior, report)
        verify_p34(args.p34_prior, report)
        report["arm_compile_flags"] = {arm: compile_flags(arm) for arm in ARMS}
        commands = {}
        report["commands"] = commands

        def logged(command, name):
            command = list(map(str, command))
            commands[name] = command
            with (args.out / (name + ".log")).open("wb") as log:
                subprocess.run(command, stdout=log, stderr=subprocess.STDOUT,
                               timeout=900, check=True)

        source_root = root / "r5900"
        include = ["-I" + str(source_root / p) for p in ("include", "include/ee", "src/runtime")]
        helpers = ("src/runtime/ee_memory.cpp", "src/runtime/ee_unaligned.cpp",
                   "src/runtime/ee_exceptions.cpp", "src/runtime/ee_vu0.cpp",
                   "src/ee/recompiled_functions.cpp", "src/ee/ee_dispatcher.cpp")
        helper_objects = []
        for index, name in enumerate(helpers):
            obj = args.out / f"helper-{index}.obj"
            logged([cxx, "-std=c++23", "-O2", *include, "-c", source_root / name,
                    "-o", obj], f"helper-{index}")
            helper_objects.append(obj)
        dispatch_source = args.out / "dispatch.cpp"
        dispatch_source.write_text(link.build_dispatch_source(metadata, functions), encoding="utf-8")
        dispatch_obj = args.out / "dispatch.obj"
        logged([cxx, "-std=c++23", "-O2", *include, "-c", dispatch_source,
                "-o", dispatch_obj], "dispatch")
        report["helper_artifacts"] = {p.name: digest(p) for p in (*helper_objects, dispatch_obj, dispatch_source)}
        for arm in ARMS:
            (args.out / arm).mkdir()
        def compile_one(owner):
            ir = originals[owner]
            result = {}
            for arm in ARMS:
                obj = args.out / arm / (ir.stem + ".obj")
                logged([clang, *compile_flags(arm), "-c", ir, "-o", obj],
                       arm + "-" + ir.stem)
                result[arm] = obj
            return owner, result

        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            objects = dict(pool.map(compile_one, sorted(originals)))
        report["objects"] = {f"{o:08x}": {arm: {"sha256": digest(obj), "bytes": obj.stat().st_size}
                              for arm, obj in v.items()} for o, v in objects.items()}
        with zipfile.ZipFile(args.p34_prior) as archive:
            report["control_reproduction"] = {
                f"{o:08x}": passes.identical_coff(v["control-O3"].read_bytes(),
                    archive.read("control-O3/" + v["control-O3"].name))
                for o, v in objects.items()}
        require(all(report["control_reproduction"].values()), "P35 matched control changed")
        report["coff_equivalence"] = {
            arm: {f"{o:08x}": passes.identical_coff(v["control-O3"].read_bytes(), v[arm].read_bytes())
                  for o, v in objects.items()} for arm in ARMS[1:]}
        skipped = [arm for arm in ARMS[1:] if all(report["coff_equivalence"][arm].values())]
        active = tuple(arm for arm in ARMS if arm not in skipped)
        report["skipped_identical_arms"] = skipped
        report["active_arms"] = list(active)
        report["expected_measurement_rows"] = 3 * len(active) * len(corpus["captures"]) if len(active) > 1 else 0
        libraries = {}
        for arm in active:
            folder = args.out / arm
            selected = [objects[o][arm] for o in sorted(objects)]
            library = folder / "game-translated.dll"
            logged([cxx, "-std=c++23", "-O2", "-shared", *selected, *helper_objects,
                    dispatch_obj, "-o", library], arm + "-link")
            libraries[arm] = library
        report["libraries"] = {arm: {"sha256": digest(p), "bytes": p.stat().st_size}
                               for arm, p in libraries.items()}
        # Each arm must pass the complete traced gate before any timings.
        report["gate_rows"] = []
        for arm in active:
            for case in corpus["captures"]:
                name = f"entry-{case['entry']:08x}"
                gate = offline.run_fixture(fixture, libraries[arm], args.out / "corpus" / name,
                                           case, args.out / (arm + "-gate-" + name))
                report["gate_rows"].append(dict(gate, arm=arm, library_sha256=report["libraries"][arm]["sha256"]))
        for repeat, arm, case in matrix(corpus["captures"], 3 if len(active) > 1 else 0, active):
            name = f"round-{repeat}-{arm}-{case['entry']:08x}"
            print("P35", name, flush=True)
            library = libraries[arm]
            require(digest(library) == report["libraries"][arm]["sha256"], "P35 DLL changed")
            command = [str(fixture), str(library), str(args.out / "corpus" / f"entry-{case['entry']:08x}"),
                       str(case["entry"]), str(case["owner"]), str(case["reason"]), str(args.repetitions)]
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    timeout=300, check=False)
            (args.out / (name + ".stdout")).write_bytes(result.stdout)
            (args.out / (name + ".stderr")).write_bytes(result.stderr)
            require(result.returncode == 0 and not result.stderr, "P35 replay failed: " + name)
            row = timing.parse_measurement(result.stdout, case, args.repetitions)
            report["rows"].append(dict(row, arm=arm, round=repeat, entry=case["entry"], owner=case["owner"],
                command=command, library_sha256=report["libraries"][arm]["sha256"],
                stdout_sha256=targets.sha(result.stdout), stderr_sha256=targets.sha(result.stderr)))
        require(len(report["rows"]) == report["expected_measurement_rows"] and
                len(report["gate_rows"]) == len(active) * len(corpus["captures"]) and git_identity(root) == source and
                digest(args.retail_dll) == retail_hash and digest(fixture) == report["fixture_sha256"] and
                all(digest(libraries[a]) == report["libraries"][a]["sha256"] for a in active) and
                all(digest(p) == report["owner_modules"][f"{o:08x}"] for o, p in originals.items()) and
                targets.corpus(args.out / "corpus", retail_hash, late=True, event_yield=True) == corpus and
                digest(args.p33_prior) == P33_SHA and digest(args.p34_prior) == P34_SHA,
                "P35 input changed or matrix incomplete")
        print("P35 exact timing samples:", len(report["rows"]) * args.repetitions, flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        report["error"] = str(error)
        print("EE late codegen stopped:", error, flush=True)
    finally:
        if created:
            (args.out / "ee-late-codegen.json").write_text(
                json.dumps(report, indent=2) + "\n", encoding="utf-8")
            with zipfile.ZipFile(str(args.out) + ".zip", "x", zipfile.ZIP_DEFLATED,
                                 compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file() and not path.is_relative_to(args.out / "corpus"):
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", str(args.out) + ".zip", flush=True)
    return 1 if report["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
