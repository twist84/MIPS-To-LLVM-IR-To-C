#!/usr/bin/env python3
"""P25: matched diagnostic EE entry timing, reusing the P24 Windows libraries."""
import argparse
import csv
import io
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import zipfile

import ee_replay_targets as targets
import replay_ee_offline as offline
from replay_ps2_patch_host_pgo import git_identity
from vu1_register_pilot import host_configuration

P24_SHA = "77f29916755acd133c68c66c7092857f0a5df81377eb2c52b3fe0ee11d9b581c"
P24_SOURCE = {"parent": "e5d15998912a8a7fb8ef3c9a9dd28c9045fb7588",
              "r5900": "1d755ced8ce10459630953a35bbfb6eb86047fc9"}
P23_SHA = "7a1e361868327b1b9702206e8977f5cfc93019559c0850220e26674b9c79f023"
ARMS = {"control-O3": "prior/O3/game-translated.dll",
        "shared": "shared/game-translated.dll",
        "inline": "inline/game-translated.dll"}
TIMING_COLUMNS = ("iteration", "resolve_invoke_ns", "empty_clock_ns")
require, digest = offline.require, offline.digest


def restore_libraries(path, out, corpus):
    require(digest(path) == P24_SHA, "P24 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(len(archive.namelist()) == len(set(archive.namelist())) == 102 and
                archive.testzip() is None, "P24 archive duplicate/CRC failure")
        report = json.loads(archive.read("ee-independent-entries.json"))
        require(report["schema"] == "ee-independent-entries-v1" and
                report["error"] is None and report["source"] == P24_SOURCE and
                report["p22_sha256"] == offline.P22_SHA and report["p23_sha256"] == P23_SHA,
                "P24 provenance differs")
        hashes = {"prior/" + k: v for k, v in report["retained_sha256"].items()}
        require(len(hashes) == 14 and set(report["artifacts"]) == {"shared", "inline"},
                "P24 artifact inventory differs")
        for arm, items in report["artifacts"].items():
            for name, identity in items.items():
                member = arm + "/" + name
                data = archive.read(member)
                require(len(data) == identity["bytes"] and targets.sha(data) == identity["sha256"],
                        "P24 candidate artifact differs")
                hashes[member] = identity["sha256"]
        require(len(hashes) == 38, "P24 artifact count differs")
        for name, expected in hashes.items():
            require(targets.sha(archive.read(name)) == expected, "P24 retained artifact differs")
        cases = {c["entry"]: c for c in corpus["captures"]}
        require(len(report["rows"]) == 24 and
                {(r["arm"], r["entry"]) for r in report["rows"]} ==
                {(arm, entry) for arm in ARMS for entry in cases}, "P24 matrix incomplete")
        for row in report["rows"]:
            name = f"{row['arm']}-{row['entry']:08x}"
            stdout, stderr = archive.read(name + ".stdout"), archive.read(name + ".stderr")
            require(targets.sha(stdout) == row["stdout_sha256"] and not stderr and
                    targets.sha(stderr) == row["stderr_sha256"], "P24 raw receipt differs")
            reader = csv.DictReader(io.StringIO(stdout.decode("ascii")))
            require(reader.fieldnames == list(offline.COLUMNS), "P24 receipt schema differs")
            actual, = list(reader)
            require(all(int(value) == row[key] for key, value in actual.items()) and
                    row["exact"] == 1 and row["callbacks"] == 0 and
                    all(row[k] == 1 for k in targets.EQUALITY) and
                    row["owner"] == cases[row["entry"]]["owner"] and
                    row["events"] == cases[row["entry"]]["events"] and
                    row["library_sha256"] == hashes[ARMS[row["arm"]]],
                    "P24 execution receipt differs")
        libraries = {}
        for arm, member in ARMS.items():
            dest = out / arm / "game-translated.dll"
            dest.parent.mkdir(parents=True)
            dest.write_bytes(archive.read(member))
            require(digest(dest) == hashes[member], "restored P24 DLL differs")
            libraries[arm] = {"sha256": hashes[member], "bytes": dest.stat().st_size}
    return report, libraries


def parse_measurement(stdout, case, repetitions):
    lines = stdout.decode("ascii").splitlines()
    require(len(lines) == 3 + repetitions, "timing sample count differs")
    reader = csv.DictReader(lines[:2])
    require(reader.fieldnames == list(offline.COLUMNS), "traced receipt schema differs")
    row, = list(reader)
    observed = {k: int(v) for k, v in row.items()}
    require(observed["entry"] == case["entry"] and observed["owner"] == case["owner"] and
            observed["events"] == case["events"] and observed["callbacks"] == 0 and
            observed["exact"] == 1 and all(observed[k] == 1 for k in targets.EQUALITY),
            "traced correctness gate differs")
    reader = csv.DictReader(lines[2:])
    require(reader.fieldnames == list(TIMING_COLUMNS), "timing columns differ")
    elapsed, empty = [], []
    for i, row in enumerate(reader):
        index, duration, overhead = (int(row[k]) for k in TIMING_COLUMNS)
        require(index == i and duration >= 0 and overhead >= 0,
                "invalid timing sample")
        elapsed.append(duration)
        empty.append(overhead)
    require(len(elapsed) == repetitions, "timing repetitions differ")
    return {"traced_receipt": observed, "repetitions": repetitions,
            "resolve_invoke_ns_median": statistics.median(elapsed),
            "resolve_invoke_ns_mean": statistics.mean(elapsed),
            "resolve_invoke_ns_min": min(elapsed),
            "resolve_invoke_ns_max": max(elapsed),
            "empty_clock_ns_median": statistics.median(empty),
            "observer_disabled": True, "all_repetitions_exact": True}


def matrix(cases, rounds):
    names = list(ARMS)
    # Rotate arms per case and round; never overlap measured execution.
    for repeat in range(rounds):
        for index, case in enumerate(cases):
            offset = (index + repeat) % len(names)
            for arm in names[offset:] + names[:offset]:
                yield repeat + 1, arm, case


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p22-prior", "p24-prior", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--repetitions", type=int, default=64)
    parser.add_argument("--rounds", type=int, default=3)
    args = parser.parse_args()
    summary = {"schema": "ee-entry-timing-v1", "error": None, "rows": [],
               "performance_accepted": False, "diagnostic_only": True,
               "full_ram_reset_per_invocation": True, "warmups_per_run": 8}
    created = False
    try:
        require(os.name == "nt" and 1 <= args.jobs <= 32 and
                16 <= args.repetitions <= 4096 and 3 <= args.rounds <= 9 and
                args.rounds % 3 == 0, "invalid Windows timing limits")
        for key, value in vars(args).items():
            if isinstance(value, Path):
                setattr(args, key, value.resolve(strict=key != "out"))
        require(not Path(str(args.out) + ".zip").exists() and
                not args.out.is_relative_to(args.build_dir) and
                not args.build_dir.is_relative_to(args.out), "output overlaps build or archive exists")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        root = Path(__file__).resolve().parents[1]
        source = git_identity(root)
        summary.update(source=source, p22_sha256=offline.P22_SHA, p24_sha256=P24_SHA,
                       repetitions=args.repetitions, rounds=args.rounds)
        corpus_dir = args.out / "corpus"
        _, corpus = offline.restore_corpus(args.p22_prior, corpus_dir)
        summary["corpus_receipt_sha256"] = corpus["receipt_sha256"]
        require(corpus["exact"] == len(corpus["captures"]) == 8,
                "eight exact P22 cases required")
        prior, libraries = restore_libraries(args.p24_prior, args.out / "libraries", corpus)
        summary["libraries"] = libraries
        build = args.out / "host-build"
        config, _ = host_configuration(root, args.build_dir, build)
        config += ["-DEE_HOST_RUNTIME_PGO=OFF", "-DEE_HOST_RUNTIME_IPO=OFF",
                   "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF"]
        cxx = Path(next(item.split("=", 1)[1] for item in config
                        if item.startswith("-DCMAKE_CXX_COMPILER="))).resolve(strict=True)
        clang = cxx.with_name("clang.exe")
        require({tool.name: digest(tool) for tool in (clang, cxx)} == prior["compiler_sha256"],
                "P25 compiler differs from P24")
        summary["compiler_sha256"] = prior["compiler_sha256"]
        summary["build_commands"] = [config, ["cmake", "--build", str(build), "--target",
            "ee_offline_replay", "--parallel", str(args.jobs)]]
        for name, command in zip(("configure", "fixture-build"), summary["build_commands"], strict=True):
            with (args.out / (name + ".log")).open("wb") as log:
                subprocess.run(command, stdout=log, stderr=subprocess.STDOUT,
                               timeout=900, check=True)
        fixture = args.out / "ee_offline_replay.exe"
        shutil.copy2(build / fixture.name, fixture)
        summary["fixture_sha256"] = digest(fixture)
        for repeat, arm, case in matrix(corpus["captures"], args.rounds):
            name = f"round-{repeat}-{arm}-{case['entry']:08x}"
            print("P25", name, flush=True)
            library = args.out / "libraries" / arm / "game-translated.dll"
            folder = corpus_dir / f"entry-{case['entry']:08x}"
            require(digest(library) == libraries[arm]["sha256"], "P25 library changed")
            command = [str(fixture), str(library), str(folder), str(case["entry"]),
                       str(case["owner"]), str(case["reason"]), str(args.repetitions)]
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    timeout=300, check=False)
            (args.out / (name + ".stdout")).write_bytes(result.stdout)
            (args.out / (name + ".stderr")).write_bytes(result.stderr)
            require(result.returncode == 0 and not result.stderr,
                    "P25 replay failed: " + name)
            row = parse_measurement(result.stdout, case, args.repetitions)
            summary["rows"].append(dict(row, arm=arm, round=repeat, entry=case["entry"],
                owner=case["owner"], command=command, library_sha256=libraries[arm]["sha256"],
                stdout_sha256=targets.sha(result.stdout), stderr_sha256=targets.sha(result.stderr)))
        require(len(summary["rows"]) == 8 * 3 * args.rounds and
                git_identity(root) == source and digest(fixture) == summary["fixture_sha256"] and
                all(digest(args.out / "libraries" / arm / "game-translated.dll") == identity["sha256"]
                    for arm, identity in libraries.items()) and
                targets.corpus(corpus_dir, corpus["captures"][0]["library_sha256"]) == corpus,
                "P25 input identity changed or matrix incomplete")
        print("P25 exact timing samples:", len(summary["rows"]) * args.repetitions, flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        summary["error"] = str(error)
        print("EE entry timing stopped:", error, flush=True)
    finally:
        if created:
            (args.out / "ee-entry-timing.json").write_text(
                json.dumps(summary, indent=2) + "\n", encoding="utf-8")
            with zipfile.ZipFile(str(args.out) + ".zip", "x", zipfile.ZIP_DEFLATED,
                                 compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file() and not path.is_relative_to(args.out / "corpus") and not \
                            path.is_relative_to(args.out / "host-build"):
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", str(args.out) + ".zip", flush=True)
    return 1 if summary["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
