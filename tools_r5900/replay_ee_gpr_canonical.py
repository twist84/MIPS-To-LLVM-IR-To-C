#!/usr/bin/env python3
"""P33: matched O3 offline GPR address canonicalization on the P32 corpus."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import io
import json
import os
from pathlib import Path
import subprocess
import zipfile

import ee_gpr_canonical as canonical
import ee_replay_targets as targets
import ee_transfer_replay as feedback
import link_native_objects as link
import replay_ee_entry_timing as timing
import replay_ee_offline as offline
from replay_ps2_patch_host_pgo import git_identity

P32_SHA = "96f3def97938c61c556d587d35cad967862117d51c89a4466a9fc98c9732e25a"
P32_SOURCE = {"parent": "ff5692bc804d35e33c474c07bc7a6ca79b448628",
              "r5900": "f9a4f444aa56430522506a381593dc98264ba638"}
ARMS = ("control-O3", "hot-canonical", "all-canonical")
HOT = {0x001102b0, 0x001106a0}
require, digest = feedback.require, feedback.digest


def restore_p32(path, out, p20, reference, previous):
    require(digest(path) == P32_SHA, "P32 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        require(len(names) == len(set(names)) == 157 and archive.testzip() is None,
                "P32 archive integrity differs")
        receipt = json.loads(archive.read("relaxed-runtime.json"))
        require(receipt["error"] is None and receipt["source"] == P32_SOURCE and
                receipt["p20_prior_sha256"] == feedback.P20_SHA and
                receipt["p30_prior_sha256"] == targets.P30_SHA and
                receipt["p31_prior_sha256"] == targets.P31_SHA and
                receipt["p31_invocations_match"] is True and
                all(receipt[k] == p20[k] for k in
                    ("inputs", "native_inventory", "library_sha256", "environment")),
                "P32 provenance differs")
        captured = receipt["ee_isolated_replay"]
        require(captured["capture_exact"] is True and captured["exact"] == 8 and
                captured["callback_dependent"] == 0, "P32 exact corpus unavailable")
        targets.check_event_corpus(previous, captured)
        runs = receipt["ee_transfer_runs"]
        require([r["arm"] for r in runs] == ["control", "isolated-replay"],
                "P32 run inventory differs")
        for row in runs:
            prefix = row["folder"] + "/"
            require(row["returncode"] == 4 and all(row[k] == reference[k] for k in
                    ("fields", "instruction_attempts", "activation", "trace",
                     "raw_sha256", "display_sha256")), "P32 reference differs")
            for name, key in (("report.json", "report_sha256"),
                              ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(targets.sha(archive.read(prefix + name)) == row[key],
                        "P32 raw output differs")
            require(targets.trace(archive.read(prefix + "stdout.log")) == reference["trace"],
                    "P32 raw trace differs")
        cases = {c["entry"]: c for c in captured["captures"]}
        rows = receipt["offline_rows"]
        require(len(rows) == 8 and {r["entry"] for r in rows} == set(cases),
                "P32 offline matrix differs")
        for row in rows:
            case = cases[row["entry"]]
            name = f"offline-entry-{row['entry']:08x}"
            stdout, stderr = archive.read(name + ".stdout"), archive.read(name + ".stderr")
            require(targets.sha(stdout) == row["stdout_sha256"] and not stderr and
                    targets.sha(stderr) == row["stderr_sha256"], "P32 offline raw receipt differs")
            reader = csv.DictReader(io.StringIO(stdout.decode("ascii")))
            require(reader.fieldnames == list(offline.COLUMNS), "P32 offline schema differs")
            actual, = list(reader)
            require(all(int(v) == row[k] for k, v in actual.items()) and
                    row["owner"] == case["owner"] and row["events"] == case["events"] and
                    row["exact"] == 1 and row["callbacks"] == 0 and
                    all(row[k] == 1 for k in targets.EQUALITY), "P32 offline gate differs")
        corpus_dir = out / "corpus"
        prefix = "ee-replay-states/"
        for name in names:
            if name.startswith(prefix):
                relative = Path(name[len(prefix):])
                require(not relative.is_absolute() and ".." not in relative.parts,
                        "invalid corpus path")
                dest = corpus_dir / relative
                dest.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(name) as source, dest.open("xb") as target:
                    import shutil
                    shutil.copyfileobj(source, target)
        actual = targets.corpus(corpus_dir, receipt["library_sha256"]["projected"],
                                late=True, event_yield=True)
        require(actual == {k: v for k, v in captured.items() if k != "capture_exact"},
                "P32 reconstructed corpus differs")
        fixture = out / "ee_offline_replay.exe"
        fixture.write_bytes(archive.read(fixture.name))
        require(digest(fixture) == receipt["fixture_sha256"], "P32 fixture identity differs")
    return receipt, actual, fixture


def select_sources(path, out, p20):
    targets.late_targets(path, p20)
    with zipfile.ZipFile(path) as archive:
        report = json.loads(archive.read("ee-hot-owner-source.json"))
        metadata = json.loads(archive.read("evidence/ee_functions.json"))
        native = json.loads(archive.read("evidence/objects.json"))
        require(native["target_triple"] == "x86_64-pc-windows-msvc" and
                native["native_target"]["cpu"] == "znver2", "P30 native target differs")
        owners = {owner for _, owner in targets.LATE_TARGETS}
        functions = [dict(fn, vaddr=link.parse_u32(fn["vaddr"], "owner"),
                          block_pcs=[link.parse_u32(pc, "entry") for pc in fn["block_pcs"]])
                     for fn in metadata["functions"]]
        for entry, owner in targets.LATE_TARGETS:
            chosen = next(fn for fn in functions if entry in fn["block_pcs"])
            require(chosen["vaddr"] == owner, "P30 selected first owner differs")
        selected = [fn for fn in functions if fn["vaddr"] in owners]
        require(len(selected) == len(owners) == 5, "P33 owner inventory differs")
        modules = {row["owner"]: row for row in report["rows"]}
        originals = {}
        for fn in selected:
            owner = fn["vaddr"]
            name = Path(fn["ir_path"]).name
            require(name == modules[owner]["module"], "P30 owner module differs")
            data = archive.read("ir/" + name)
            require(targets.sha(data) == modules[owner]["ir_sha256"], "P30 module differs")
            dest = out / "original" / name
            dest.parent.mkdir(exist_ok=True)
            dest.write_bytes(data)
            originals[owner] = dest
    return metadata, selected, originals


def matrix(cases, rounds):
    for repeat in range(rounds):
        for index, case in enumerate(cases):
            offset = (repeat + index) % len(ARMS)
            for arm in ARMS[offset:] + ARMS[:offset]:
                yield repeat + 1, arm, case


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p20-prior", "p30-prior", "p31-prior", "p32-prior", "retail-dll", "clang", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--repetitions", type=int, default=64)
    args = parser.parse_args()
    report = {"schema": "ee-gpr-canonical-v1", "error": None, "rows": [],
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
        require(source["r5900"] == P32_SOURCE["r5900"], "P33 runtime pin differs")
        report.update(source=source, p20_sha256=feedback.P20_SHA, p30_sha256=targets.P30_SHA,
                      p31_sha256=targets.P31_SHA, p32_sha256=P32_SHA,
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
        for folder in ("control", "canonical"):
            (args.out / folder).mkdir()
        stats = {}
        def compile_one(owner):
            original = originals[owner]
            changed = args.out / "canonical" / original.name
            transformed, counts = canonical.canonicalize(original.read_text(encoding="utf-8"), owner)
            changed.write_text(transformed, encoding="utf-8", newline="\n")
            stats[f"{owner:08x}"] = counts
            result = {}
            for arm, ir in (("control", original), ("canonical", changed)):
                obj = args.out / arm / (ir.stem + ".obj")
                logged([clang, *flags, "-c", ir, "-o", obj], arm + "-" + ir.stem)
                result[arm] = obj
            return owner, result
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            objects = dict(pool.map(compile_one, sorted(originals)))
        report["canonicalization"] = stats
        report["objects"] = {f"{o:08x}": {arm: {"sha256": digest(obj), "bytes": obj.stat().st_size}
                              for arm, obj in v.items()} for o, v in objects.items()}
        libraries = {}
        for arm in ARMS:
            folder = args.out / arm
            folder.mkdir()
            selected = [objects[o]["canonical" if arm == "all-canonical" or
                        (arm == "hot-canonical" and o in HOT) else "control"] for o in sorted(objects)]
            library = folder / "game-translated.dll"
            logged([cxx, "-std=c++23", "-O2", "-shared", *selected, *helper_objects,
                    dispatch_obj, "-o", library], arm + "-link")
            libraries[arm] = library
        report["libraries"] = {arm: {"sha256": digest(p), "bytes": p.stat().st_size}
                               for arm, p in libraries.items()}
        # Each arm must pass the complete traced gate before any timings.
        for arm in ARMS:
            for case in corpus["captures"]:
                name = f"entry-{case['entry']:08x}"
                offline.run_fixture(fixture, libraries[arm], args.out / "corpus" / name,
                                    case, args.out / (arm + "-gate-" + name))
        for repeat, arm, case in matrix(corpus["captures"], 3):
            name = f"round-{repeat}-{arm}-{case['entry']:08x}"
            print("P33", name, flush=True)
            library = libraries[arm]
            require(digest(library) == report["libraries"][arm]["sha256"], "P33 DLL changed")
            command = [str(fixture), str(library), str(args.out / "corpus" / f"entry-{case['entry']:08x}"),
                       str(case["entry"]), str(case["owner"]), str(case["reason"]), str(args.repetitions)]
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                    timeout=300, check=False)
            (args.out / (name + ".stdout")).write_bytes(result.stdout)
            (args.out / (name + ".stderr")).write_bytes(result.stderr)
            require(result.returncode == 0 and not result.stderr, "P33 replay failed: " + name)
            row = timing.parse_measurement(result.stdout, case, args.repetitions)
            report["rows"].append(dict(row, arm=arm, round=repeat, entry=case["entry"], owner=case["owner"],
                command=command, library_sha256=report["libraries"][arm]["sha256"],
                stdout_sha256=targets.sha(result.stdout), stderr_sha256=targets.sha(result.stderr)))
        require(len(report["rows"]) == 72 and git_identity(root) == source and
                digest(args.retail_dll) == retail_hash and digest(fixture) == report["fixture_sha256"] and
                all(digest(libraries[a]) == report["libraries"][a]["sha256"] for a in ARMS) and
                all(digest(p) == report["owner_modules"][f"{o:08x}"] for o, p in originals.items()) and
                targets.corpus(args.out / "corpus", retail_hash, late=True, event_yield=True) == corpus,
                "P33 input changed or matrix incomplete")
        print("P33 exact timing samples:", 72 * args.repetitions, flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        report["error"] = str(error)
        print("EE GPR canonicalization stopped:", error, flush=True)
    finally:
        if created:
            (args.out / "ee-gpr-canonical.json").write_text(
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
