#!/usr/bin/env python3
"""P24: guarded independent entry comparison, using authenticated P22/P23."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import subprocess
import zipfile

import ee_independent_entries as independent
import ee_replay_targets as targets
import replay_ee_offline as offline
from replay_ps2_patch_host_pgo import git_identity

P23_SHA = "7a1e361868327b1b9702206e8977f5cfc93019559c0850220e26674b9c79f023"
P23_SOURCE = {"parent": "e0c8f35215a6505453e8f57c641f773f9566df45",
              "r5900": "1d755ced8ce10459630953a35bbfb6eb86047fc9"}
require = offline.require
digest = offline.digest


def restore_prior(path, out, corpus):
    require(digest(path) == P23_SHA, "P23 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(len(archive.namelist()) == len(set(archive.namelist())) == 98 and
                archive.testzip() is None, "P23 archive CRC or duplicate failure")
        report = json.loads(archive.read("ee-offline-replay.json"))
        require(report["schema"] == "ee-offline-replay-v1" and report["error"] is None and
                report["source"] == P23_SOURCE and report["p22_sha256"] == offline.P22_SHA and
                report["corpus"] == corpus, "P23 source or corpus differs")
        cases = {c["entry"]: c for c in corpus["captures"]}
        require(len(report["rows"]) == 24 and
                {(r["arm"], r["entry"]) for r in report["rows"]} ==
                {(arm, entry) for arm in ("retail-pgo", "O0", "O3") for entry in cases},
                "P23 matrix incomplete")
        for row in report["rows"]:
            name = f"{row['arm']}-{row['entry']:08x}"
            require(row["exact"] == 1 and row["callbacks"] == 0 and
                    all(row[k] == 1 for k in targets.EQUALITY) and
                    row["events"] == cases[row["entry"]]["events"] and
                    row["owner"] == cases[row["entry"]]["owner"] and
                    targets.sha(archive.read(name + ".stdout")) == row["stdout_sha256"] and
                    targets.sha(archive.read(name + ".stderr")) == row["stderr_sha256"],
                    "P23 replay receipt differs")
        for arm, artifacts in report["candidate_artifacts"].items():
            for name, expected in artifacts.items():
                require(targets.sha(archive.read(arm + "/" + name)) == expected,
                        "P23 candidate artifact differs")
        members = {"ee_offline_replay.exe": report["fixture_sha256"],
                   "O3/game-translated.dll": report["candidate_artifacts"]["O3"]["game-translated.dll"]}
        members.update({"ir/" + name: expected for name, expected in report["owner_modules"].items()})
        for name in ("dispatch.cpp", *(f"helper-{i}.obj" for i in range(6))):
            # Whole P23 archive digest binds the previously unlisted helpers.
            members[name] = targets.sha(archive.read(name))
        for name, expected in members.items():
            data = archive.read(name)
            require(targets.sha(data) == expected, "retained replay input differs")
            dest = out / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
    return report, members


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p22-prior", "p23-prior", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--clang", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=6)
    args = parser.parse_args()
    summary = {"schema": "ee-independent-entries-v1", "error": None, "rows": [],
               "performance_accepted": False, "production_cache_compatible": False}
    created = False
    try:
        require(os.name == "nt" and 1 <= args.jobs <= 32, "Windows LLVM replay required")
        for key, value in vars(args).items():
            if isinstance(value, Path):
                setattr(args, key, value.resolve(strict=key != "out"))
        require(not Path(str(args.out) + ".zip").exists(), "use a fresh output")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        root = Path(__file__).resolve().parents[1]
        source = git_identity(root)
        summary.update(source=source, p22_sha256=offline.P22_SHA, p23_sha256=P23_SHA)
        corpus_dir = args.out / "corpus"
        _, corpus = offline.restore_corpus(args.p22_prior, corpus_dir)
        prior_dir = args.out / "prior"
        prior, members = restore_prior(args.p23_prior, prior_dir, corpus)
        summary["retained_sha256"] = members
        clang = args.clang
        cxx = clang.with_name("clang++.exe")
        require({tool.name: digest(tool) for tool in (clang, cxx)} == prior["compiler_sha256"],
                "P24 compiler differs from P23")
        summary["compiler_sha256"] = prior["compiler_sha256"]
        fixture = prior_dir / "ee_offline_replay.exe"
        flags = prior["guest_compile_flags"]
        require(flags == ["-target", "x86_64-pc-windows-msvc", "-Wno-override-module", "-march=znver2"],
                "unexpected retained compile target")
        commands = {}
        summary["commands"] = commands

        def logged(command, name):
            command = list(map(str, command))
            commands[name] = command
            with (args.out / (name + ".log")).open("wb") as log:
                subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, timeout=900, check=True)

        def evaluate(arm, library):
            print("P24", arm, flush=True)
            for case in corpus["captures"]:
                name = f"{arm}-{case['entry']:08x}"
                row = offline.run_fixture(fixture, library,
                    corpus_dir / f"entry-{case['entry']:08x}", case, args.out / name)
                summary["rows"].append(dict(row, arm=arm, library_sha256=digest(library)))

        evaluate("control-O3", prior_dir / "O3/game-translated.dll")
        dispatch = args.out / "dispatch.cpp"
        dispatch.write_text(independent.dispatch_source(
            (prior_dir / "dispatch.cpp").read_text(encoding="utf-8"), targets.TARGETS), encoding="utf-8")
        dispatch_obj = args.out / "dispatch.obj"
        include = ["-I" + str(root / "r5900" / path)
                   for path in ("include", "include/ee", "src/runtime")]
        logged([cxx, "-std=c++23", "-O2", *include, "-c", dispatch, "-o", dispatch_obj], "dispatch")
        helper_objects = [prior_dir / f"helper-{i}.obj" for i in range(6)]
        owners = {}
        for entry, owner in targets.TARGETS:
            owners.setdefault(owner, []).append(entry)
        summary["artifacts"] = {}
        for policy in ("shared", "inline"):
            folder = args.out / policy
            folder.mkdir()
            ir_folder = folder / "ir"
            ir_folder.mkdir()

            def compile_one(owner):
                name = f"sub_0x{owner:x}_0x{owner:x}.ll"
                ir = ir_folder / name
                ir.write_text(independent.transform((prior_dir / "ir" / name).read_text(encoding="utf-8"),
                    owner, owners[owner], policy), encoding="utf-8")
                obj = folder / (ir.stem + ".obj")
                logged([clang, *flags, "-O3", "-c", ir, "-o", obj], f"{policy}-{ir.stem}")
                return obj

            with ThreadPoolExecutor(max_workers=args.jobs) as pool:
                objects = list(pool.map(compile_one, sorted(owners)))
            library = folder / "game-translated.dll"
            logged([cxx, "-std=c++23", "-O2", "-shared", *objects, *helper_objects,
                    dispatch_obj, "-o", library], f"{policy}-link")
            summary["artifacts"][policy] = {
                p.relative_to(folder).as_posix(): {"sha256": digest(p), "bytes": p.stat().st_size}
                for p in folder.rglob("*") if p.is_file()}
            evaluate(policy, library)
        require(len(summary["rows"]) == 24 and git_identity(root) == source and
                all(digest(prior_dir / name) == value for name, value in members.items()) and
                targets.corpus(corpus_dir, corpus["captures"][0]["library_sha256"]) == corpus,
                "P24 matrix incomplete or retained inputs changed")
        print("P24 24/24 exact independent-entry comparisons", flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        summary["error"] = str(error)
        print("Independent EE replay stopped:", error, flush=True)
    finally:
        if created:
            (args.out / "ee-independent-entries.json").write_text(
                json.dumps(summary, indent=2) + "\n", encoding="utf-8")
            with zipfile.ZipFile(str(args.out) + ".zip", "x", zipfile.ZIP_DEFLATED,
                                 compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file() and not path.is_relative_to(args.out / "corpus"):
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", str(args.out) + ".zip", flush=True)
    return 1 if summary["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
