#!/usr/bin/env python3
"""P27: inline the existing EE instruction-count helper, not guest semantics."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

import ee_replay_targets as targets
import replay_ee_entry_timing as timing
import replay_ee_independent_entries as independent
import replay_ee_offline as offline
from replay_ps2_patch_host_pgo import git_identity

ARMS = ("control-O3", "bounded-inline", "all-inline")
LARGE_OWNER = 0x001bcee0
P25_SHA = "b6bd4a8a4d028adb0773094d5269cc83ca9f4421a0842e75549d3e6b87bbf5c1"
P25_FIXTURE_SHA = "9b7d01b7358e02de93e9585e27961dd1ef41a999bcf29140d019d37f0b12f82b"
P26_SHA = "0a2ddaeb38ecde002728a442fe92dd23819c4ad61310878d1d3bfa1381b81666"
require, digest = offline.require, offline.digest
SIGNATURE = re.compile(
    r"(?m)^define internal void @ee_count_guest_instruction\(ptr %rt, i32 %pc, i32 %opcode\) \{$")


def transform(source):
    """Only change the private helper's inlining attribute; keep all paths."""
    source = source.replace("\r\n", "\n")
    matches = list(SIGNATURE.finditer(source))
    require(len(matches) == 1, "unexpected instruction accounting helper")
    require("call void @ee_count_guest_instruction(" in source,
            "no instruction accounting call sites")
    return SIGNATURE.sub(
        "define internal void @ee_count_guest_instruction(ptr %rt, i32 %pc, i32 %opcode) alwaysinline {",
        source, count=1)


def matrix(cases, rounds):
    for repeat in range(rounds):
        for index, case in enumerate(cases):
            offset = (repeat + index) % len(ARMS)
            for arm in ARMS[offset:] + ARMS[:offset]:
                yield repeat + 1, arm, case


def restore_fixture(path, out, corpus, prior):
    require(digest(path) == P25_SHA, "P25 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(len(archive.namelist()) == len(set(archive.namelist())) == 151 and
                archive.testzip() is None, "P25 archive integrity differs")
        report = json.loads(archive.read("ee-entry-timing.json"))
        require(report["error"] is None and report["p22_sha256"] == offline.P22_SHA and
                report["corpus_receipt_sha256"] == corpus["receipt_sha256"] and
                report["compiler_sha256"] == prior["compiler_sha256"] and
                report["fixture_sha256"] == P25_FIXTURE_SHA and
                len(report["rows"]) == 72 and all(
                    r["all_repetitions_exact"] and r["repetitions"] == 64 for r in report["rows"]),
                "P25 fixture qualification differs")
        data = archive.read("ee_offline_replay.exe")
        require(targets.sha(data) == P25_FIXTURE_SHA, "P25 fixture hash differs")
        out.write_bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p22-prior", "p23-prior", "p25-prior", "out", "clang"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--repetitions", type=int, default=64)
    args = parser.parse_args()
    report = {"schema": "ee-count-inline-v1", "error": None, "rows": [],
              "performance_accepted": False, "diagnostic_only": True,
              "production_cache_compatible": False}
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
        report.update(source=source, p22_sha256=offline.P22_SHA,
                      p23_sha256=independent.P23_SHA, p25_sha256=P25_SHA,
                      decision_p26_sha256=P26_SHA, repetitions=args.repetitions, rounds=3)
        corpus_dir = args.out / "corpus"
        _, corpus = offline.restore_corpus(args.p22_prior, corpus_dir)
        report["corpus_receipt_sha256"] = corpus["receipt_sha256"]
        prior_dir = args.out / "prior"
        prior, retained = independent.restore_prior(args.p23_prior, prior_dir, corpus)
        with zipfile.ZipFile(args.p23_prior) as archive:
            for name, expected in prior["candidate_artifacts"]["O3"].items():
                if name.endswith(".obj"):
                    member = "O3/" + name
                    data = archive.read(member)
                    require(targets.sha(data) == expected, "P23 O3 object identity differs")
                    (prior_dir / member).write_bytes(data)
                    retained[member] = expected
            data = archive.read("dispatch.obj")
            (prior_dir / "dispatch.obj").write_bytes(data)
            retained["dispatch.obj"] = targets.sha(data)
        report["retained_sha256"] = retained
        fixture = args.out / "ee_offline_replay.exe"
        restore_fixture(args.p25_prior, fixture, corpus, prior)
        report["fixture_sha256"] = P25_FIXTURE_SHA
        clang = args.clang
        cxx = clang.with_name("clang++.exe")
        require({tool.name: digest(tool) for tool in (clang, cxx)} == prior["compiler_sha256"],
                "P27 compiler differs from P23")
        report["compiler_sha256"] = prior["compiler_sha256"]
        flags = prior["guest_compile_flags"]
        require(flags == ["-target", "x86_64-pc-windows-msvc", "-Wno-override-module", "-march=znver2"],
                "unexpected retained compile flags")
        owners = sorted({owner for _, owner in targets.TARGETS})
        names = {owner: f"sub_0x{owner:x}_0x{owner:x}.ll" for owner in owners}
        require(set(names.values()) == set(prior["owner_modules"]), "P23 owners differ")
        commands = {}
        report["commands"] = commands

        def logged(command, name):
            command = list(map(str, command))
            commands[name] = command
            with (args.out / (name + ".log")).open("wb") as log:
                subprocess.run(command, stdout=log, stderr=subprocess.STDOUT,
                               timeout=900, check=True)

        candidate = args.out / "all-inline"
        candidate.mkdir()
        (candidate / "ir").mkdir()

        def compile_one(owner):
            name = names[owner]
            ir = candidate / "ir" / name
            original = (prior_dir / "ir" / name).read_text(encoding="utf-8")
            ir.write_text(transform(original), encoding="utf-8")
            obj = candidate / (ir.stem + ".obj")
            logged([clang, *flags, "-O3", "-c", ir, "-o", obj], "compile-" + ir.stem)
            return owner, obj

        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            changed = dict(pool.map(compile_one, owners))
        original = {owner: prior_dir / "O3" / (Path(names[owner]).stem + ".obj")
                    for owner in owners}
        helper_objects = [prior_dir / f"helper-{i}.obj" for i in range(6)]
        dispatch = prior_dir / "dispatch.obj"
        libraries = {"control-O3": prior_dir / "O3/game-translated.dll"}
        report["object_sizes"] = {}
        report["artifacts"] = {}
        for arm in ARMS:
            selected = {owner: (changed[owner] if arm == "all-inline" or
                                (arm == "bounded-inline" and owner != LARGE_OWNER)
                                else original[owner]) for owner in owners}
            report["object_sizes"][arm] = {names[owner]: obj.stat().st_size
                                           for owner, obj in selected.items()}
            if arm == "control-O3":
                continue
            folder = args.out / arm
            folder.mkdir(exist_ok=True)
            library = folder / "game-translated.dll"
            logged([cxx, "-std=c++23", "-O2", "-shared", *selected.values(),
                    *helper_objects, dispatch, "-o", library], arm + "-link")
            libraries[arm] = library
            report["artifacts"][arm] = {
                p.relative_to(folder).as_posix(): {"sha256": digest(p), "bytes": p.stat().st_size}
                for p in folder.rglob("*") if p.is_file()}
        report["libraries"] = {arm: {"sha256": digest(path), "bytes": path.stat().st_size}
                               for arm, path in libraries.items()}
        for repeat, arm, case in matrix(corpus["captures"], 3):
            name = f"round-{repeat}-{arm}-{case['entry']:08x}"
            print("P27", name, flush=True)
            library = libraries[arm]
            require(digest(library) == report["libraries"][arm]["sha256"], "P27 DLL changed")
            command = [str(fixture), str(library), str(corpus_dir / f"entry-{case['entry']:08x}"),
                       str(case["entry"]), str(case["owner"]), str(case["reason"]), str(args.repetitions)]
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    timeout=300, check=False)
            (args.out / (name + ".stdout")).write_bytes(result.stdout)
            (args.out / (name + ".stderr")).write_bytes(result.stderr)
            require(result.returncode == 0 and not result.stderr, "P27 replay failed: " + name)
            row = timing.parse_measurement(result.stdout, case, args.repetitions)
            report["rows"].append(dict(row, arm=arm, round=repeat, entry=case["entry"],
                owner=case["owner"], command=command,
                library_sha256=report["libraries"][arm]["sha256"],
                stdout_sha256=targets.sha(result.stdout), stderr_sha256=targets.sha(result.stderr)))
        require(len(report["rows"]) == 72 and git_identity(root) == source and
                all(digest(prior_dir / name) == expected for name, expected in retained.items()) and
                digest(fixture) == P25_FIXTURE_SHA and
                all(digest(libraries[arm]) == identity["sha256"]
                    for arm, identity in report["libraries"].items()) and
                targets.corpus(corpus_dir, corpus["captures"][0]["library_sha256"]) == corpus,
                "P27 input changed or matrix incomplete")
        print("P27 exact timing samples:", 72 * args.repetitions, flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        report["error"] = str(error)
        print("EE count inline stopped:", error, flush=True)
    finally:
        if created:
            (args.out / "ee-count-inline.json").write_text(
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
