#!/usr/bin/env python3
"""P36: matched mixed O3/O2 guest-owner policy using only P35 objects."""
import argparse
import csv
import io
import json
import os
from pathlib import Path
import subprocess
import zipfile

import ee_replay_targets as targets
import ee_transfer_replay as feedback
import replay_ee_entry_timing as timing
import replay_ee_offline as offline
from replay_ee_gpr_canonical import P32_SHA, P32_SOURCE, restore_p32, select_sources
from replay_ee_late_ir_layout import P33_SHA, verify_p33
from replay_ee_late_codegen import P34_SHA, verify_p34, matrix, compile_flags
from replay_ps2_patch_host_pgo import git_identity

P35_SHA = "386d869c02950a90e652d001ee3a0cca4eb4ffebc779986f366c0cf23d185132"
P35_SOURCE = {"parent": "36ef576e6329592c5bf261b4bad9fde495b66858",
              "r5900": P32_SOURCE["r5900"]}
OWNERS = (0x0010a940, 0x001102b0, 0x001106a0, 0x00185830, 0x00185cb0)
ARMS = ("control-O3", "O2", "mixed-main-O3", "secondary-O2")
require, digest = feedback.require, feedback.digest


def owner_policy(arm, owners):
    require(set(owners) == set(OWNERS), "mixed owner inventory differs")
    require(arm in ARMS, "unknown mixed policy")
    return {o: ("O2" if arm == "O2" or
                (arm == "mixed-main-O3" and o != 0x001102b0) or
                (arm == "secondary-O2" and o == 0x001106a0)
                else "control-O3") for o in sorted(owners)}


def restore_p35(path, out, current, corpus):
    require(digest(path) == P35_SHA, "P35 archive identity differs")
    retained, objects, libraries = {}, {}, {}
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        require(len(names) == len(set(names)) == 423 and archive.testzip() is None,
                "P35 archive integrity differs")
        report = json.loads(archive.read("ee-late-codegen.json"))
        arms = ("control-O3", "O2", "Os", "Oz", "O3-no-vector")
        cases = {c["entry"]: c for c in corpus["captures"]}
        require(report["schema"] == "ee-late-codegen-v1" and
                report["source"] == P35_SOURCE and report["error"] is None and
                report["active_arms"] == list(arms) and not report["skipped_identical_arms"] and
                report["arm_compile_flags"] == {a: compile_flags(a) for a in arms} and
                all(report[k] == current[k] for k in
                    ("p20_sha256", "p30_sha256", "p31_sha256", "p32_sha256", "p33_sha256",
                     "p34_sha256", "corpus_receipt_sha256", "fixture_sha256", "owner_modules",
                     "compiler_sha256", "guest_compile_flags")),
                "P35 provenance, corpus, or compiler differs")
        require(set(report["objects"]) == {f"{o:08x}" for o in OWNERS} and
                set(report["control_reproduction"]) == set(report["objects"]) and
                all(report["control_reproduction"].values()) and
                set(report["libraries"]) == set(arms), "P35 object inventory differs")
        require(len(report["rows"]) == 120 and
                {(r["arm"], r["round"], r["entry"]) for r in report["rows"]} ==
                {(a, n, e) for a in arms for n in (1, 2, 3) for e in cases},
                "P35 timing matrix differs")
        for row in report["rows"]:
            name = f"round-{row['round']}-{row['arm']}-{row['entry']:08x}"
            stdout, stderr = archive.read(name + ".stdout"), archive.read(name + ".stderr")
            require(targets.sha(stdout) == row["stdout_sha256"] and not stderr and
                    targets.sha(stderr) == row["stderr_sha256"], "P35 raw timing receipt differs")
            parsed = timing.parse_measurement(stdout, cases[row["entry"]], 64)
            require(all(row[k] == v for k, v in parsed.items()) and
                    row["library_sha256"] == report["libraries"][row["arm"]]["sha256"],
                    "P35 timing receipt differs")
        require(len(report["retail_rows"]) == 8 and len(report["gate_rows"]) == 40 and
                {r["entry"] for r in report["retail_rows"]} == set(cases) and
                {(r["arm"], r["entry"]) for r in report["gate_rows"]} ==
                {(a, e) for a in arms for e in cases}, "P35 traced gate inventory differs")
        for row in report["retail_rows"] + report["gate_rows"]:
            arm = row.get("arm")
            name = (arm + "-gate-" if arm else "retail-") + f"entry-{row['entry']:08x}"
            stdout, stderr = archive.read(name + ".stdout"), archive.read(name + ".stderr")
            require(targets.sha(stdout) == row["stdout_sha256"] and not stderr and
                    targets.sha(stderr) == row["stderr_sha256"], "P35 gate raw receipt differs")
            reader = csv.DictReader(io.StringIO(stdout.decode("ascii")))
            require(reader.fieldnames == list(offline.COLUMNS), "P35 gate schema differs")
            actual, = list(reader)
            case = cases[row["entry"]]
            require(all(int(v) == row[k] for k, v in actual.items()) and
                    row["owner"] == case["owner"] and row["events"] == case["events"] and
                    row["callbacks"] == 0 and row["exact"] == 1 and
                    all(row[k] == 1 for k in targets.EQUALITY), "P35 traced gate differs")
            if arm:
                require(row["library_sha256"] == report["libraries"][arm]["sha256"],
                        "P35 gate library differs")

        def checked(name, expected, size=None, keep=False):
            raw = archive.read(name)
            require(targets.sha(raw) == expected and (size is None or len(raw) == size),
                    "P35 artifact differs: " + name)
            if keep:
                dest = out / "prior" / name
                dest.parent.mkdir(parents=True, exist_ok=True)
                with dest.open("xb") as stream:
                    stream.write(raw)
                retained[name] = expected
                return dest

        checked("ee_offline_replay.exe", current["fixture_sha256"])
        for owner in OWNERS:
            key = f"{owner:08x}"
            name = f"sub_0x{owner:x}_0x{owner:x}"
            checked(f"original/{name}.ll", current["owner_modules"][key])
            identities = report["objects"][key]
            require(set(identities) == set(arms), "P35 object policies differ")
            objects[owner] = {}
            for arm, identity in identities.items():
                obj = checked(f"{arm}/{name}.obj", identity["sha256"], identity["bytes"],
                              keep=arm in ARMS[:2])
                if obj is not None:
                    objects[owner][arm] = obj
        for arm, identity in report["libraries"].items():
            library = checked(f"{arm}/game-translated.dll", identity["sha256"], identity["bytes"],
                              keep=arm in ARMS[:2])
            if library is not None:
                libraries[arm] = library
        require(set(report["helper_artifacts"]) ==
                {f"helper-{i}.obj" for i in range(6)} | {"dispatch.obj", "dispatch.cpp"},
                "P35 helper inventory differs")
        for name, expected in report["helper_artifacts"].items():
            checked(name, expected, keep=True)
    require(len(retained) == 20 and all(digest(out / "prior" / name) == expected
                for name, expected in retained.items()), "P35 restored artifact inventory differs")
    return retained, objects, libraries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p20-prior", "p30-prior", "p31-prior", "p32-prior", "p33-prior", "p34-prior", "p35-prior", "retail-dll", "clang", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--repetitions", type=int, default=64)
    args = parser.parse_args()
    report = {"schema": "ee-late-codegen-mixed-v1", "error": None, "rows": [],
              "retail_rows": [], "performance_accepted": False, "diagnostic_only": True}
    created = False
    try:
        require(os.name == "nt" and
                16 <= args.repetitions <= 4096, "invalid Windows replay options")
        for key, value in vars(args).items():
            if isinstance(value, Path):
                setattr(args, key, value.resolve(strict=key != "out"))
        require(not Path(str(args.out) + ".zip").exists(), "use a fresh output")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        root = Path(__file__).resolve().parents[1]
        source = git_identity(root)
        require(source["r5900"] == P32_SOURCE["r5900"], "P36 runtime pin differs")
        report.update(source=source, p20_sha256=feedback.P20_SHA, p30_sha256=targets.P30_SHA,
                      p31_sha256=targets.P31_SHA, p32_sha256=P32_SHA, p33_sha256=P33_SHA, p34_sha256=P34_SHA, p35_sha256=P35_SHA,
                      repetitions=args.repetitions, rounds=4)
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
        retained, objects, libraries = restore_p35(args.p35_prior, args.out, report, corpus)
        report["retained_artifacts"] = retained
        commands = {}
        report["commands"] = commands

        def logged(command, name):
            command = list(map(str, command))
            commands[name] = command
            with (args.out / (name + ".log")).open("wb") as log:
                subprocess.run(command, stdout=log, stderr=subprocess.STDOUT,
                               timeout=900, check=True)

        helper_objects = [args.out / "prior" / f"helper-{i}.obj" for i in range(6)]
        dispatch_obj = args.out / "prior" / "dispatch.obj"
        active = ARMS
        report["active_arms"] = list(active)
        report["expected_measurement_rows"] = 4 * len(active) * len(corpus["captures"])
        report["object_selection"] = {}
        report["object_bytes"] = {}
        for arm in active:
            policies = owner_policy(arm, objects)
            selected = [objects[o][policies[o]] for o in sorted(objects)]
            report["object_selection"][arm] = {
                f"{o:08x}": {"policy": policies[o], "sha256": digest(objects[o][policies[o]])}
                for o in sorted(objects)}
            report["object_bytes"][arm] = sum(obj.stat().st_size for obj in selected)
            if arm in libraries:
                continue
            folder = args.out / arm
            folder.mkdir()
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
        for repeat, arm, case in matrix(corpus["captures"], 4, active):
            name = f"round-{repeat}-{arm}-{case['entry']:08x}"
            print("P36", name, flush=True)
            library = libraries[arm]
            require(digest(library) == report["libraries"][arm]["sha256"], "P36 DLL changed")
            command = [str(fixture), str(library), str(args.out / "corpus" / f"entry-{case['entry']:08x}"),
                       str(case["entry"]), str(case["owner"]), str(case["reason"]), str(args.repetitions)]
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    timeout=300, check=False)
            (args.out / (name + ".stdout")).write_bytes(result.stdout)
            (args.out / (name + ".stderr")).write_bytes(result.stderr)
            require(result.returncode == 0 and not result.stderr, "P36 replay failed: " + name)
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
                digest(args.p33_prior) == P33_SHA and digest(args.p34_prior) == P34_SHA and
                digest(args.p35_prior) == P35_SHA and
                all(digest(args.out / "prior" / name) == expected for name, expected in retained.items()),
                "P36 input changed or matrix incomplete")
        print("P36 exact timing samples:", len(report["rows"]) * args.repetitions, flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        report["error"] = str(error)
        print("EE mixed codegen stopped:", error, flush=True)
    finally:
        if created:
            (args.out / "ee-late-codegen-mixed.json").write_text(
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
