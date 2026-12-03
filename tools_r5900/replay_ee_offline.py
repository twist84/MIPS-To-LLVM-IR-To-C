#!/usr/bin/env python3
"""P23: replay the exact P22 EE corpus in retail PGO, fresh O0 and O3 modules.

No full-game executions, guest inventory writes or VU1 rebuilds. These are
correctness comparisons, not timings. Only the five authenticated owner
modules are compiled and linked in the experimental DLLs.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

import ee_replay_targets as targets
import ee_transfer_replay as feedback
import link_native_objects as link
import replay_ps2_patch_host_pgo as host
from vu1_register_pilot import host_configuration

P22_SHA = "889529a0afb12ea6eb3df5c929802ca3f95d11be3988e25bba6d4c02f458db65"
P22_SOURCE = {"parent": "b5ad626981bbb30e182099b4df6c2cc109d271f4",
              "r5900": "2d2615f4d572a70aebb2f840513b24240644bd3d"}
require = feedback.require
digest = feedback.digest
COLUMNS = ("entry", "owner", "events", "callbacks", *targets.EQUALITY, "exact")


def restore_corpus(archive_path, out):
    require(digest(archive_path) == P22_SHA, "P22 archive identity differs")
    with zipfile.ZipFile(archive_path) as archive:
        names = archive.namelist()
        require(len(names) == len(set(names)) == 139 and archive.testzip() is None,
                "P22 archive duplicate or CRC failure")
        receipt = json.loads(archive.read("relaxed-runtime.json"))
        require(receipt["source"] == P22_SOURCE and receipt["error"] is None and
                receipt["p20_prior_sha256"] == feedback.P20_SHA and
                receipt["p21_prior_sha256"] == targets.P21_SHA and
                receipt["host_pgo"] == "off", "P22 provenance differs")
        captured = receipt["ee_isolated_replay"]
        require(captured["capture_exact"] is True and captured["exact"] == 8 and
                captured["callback_dependent"] == 0, "P22 exact corpus unavailable")
        rows = receipt["ee_transfer_runs"]
        require([r["arm"] for r in rows] == ["control", "isolated-replay"],
                "P22 run identities differ")
        for row in rows:
            require(row["returncode"] == 4 and row["instruction_attempts"] == 12137370490 and
                    row["fields"] == 2508, "P22 execution incomplete")
            for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                              ("gs-webgpu-display.ppm", "display_sha256")):
                require(targets.sha(archive.read(row["folder"] + "/" + name)) == row[key],
                        "P22 raw output differs")
            require(targets.trace(archive.read(row["folder"] + "/stdout.log")) == row["trace"],
                    "P22 dispatch trace differs")
        for key in ("trace", "raw_sha256", "display_sha256", "activation", "instruction_attempts"):
            require(rows[0][key] == rows[1][key], "P22 live parity differs: " + key)
        states = [json.loads(archive.read(r["folder"] + "/report.json")) for r in rows]
        for state in states:
            state.pop("vu1_worker")
        require(states[0] == states[1], "P22 raw architectural reports differ")
        prefix = "ee-replay-states/"
        for name in names:
            if name.startswith(prefix):
                relative = Path(name[len(prefix):])
                require(not relative.is_absolute() and ".." not in relative.parts,
                        "invalid corpus member")
                path = out / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(name) as source, path.open("xb") as dest:
                    shutil.copyfileobj(source, dest)
        actual = targets.corpus(out, receipt["library_sha256"]["projected"])
        require(actual == {k: v for k, v in captured.items() if k != "capture_exact"},
                "P22 reconstructed corpus differs")
    return receipt, actual


def select_modules(generation, receipt):
    comparison = generation / "matched-comparison.json"
    expected = receipt["authentication"]["ownership"]
    require(digest(comparison) == expected["comparison_sha256"],
            "matched generation comparison identity differs")
    report = json.loads(comparison.read_text(encoding="utf-8"))
    require(report["key"] == expected["generation"] and report["native"]["complete"] is True,
            "matched generation is incomplete")
    meta_path = generation / "projected" / "ir" / "ee_functions.json"
    arm = report["arms"]["projected"]
    require(digest(meta_path) == arm["metadata_sha256"] ==
            receipt["authentication"]["projected_metadata_sha256"],
            "projected metadata identity differs")
    manifest = generation / "projected" / "objects" / "objects.json"
    require(digest(manifest) == report["native"]["manifest_sha256"]["projected"],
            "projected object manifest differs")
    native = json.loads(manifest.read_text(encoding="utf-8"))
    metadata = json.loads(meta_path.read_text(encoding="utf-8"))
    functions = []
    for fn in metadata["functions"]:
        functions.append(dict(fn, vaddr=link.parse_u32(fn["vaddr"], "owner"),
                              block_pcs=[link.parse_u32(pc, "entry") for pc in fn["block_pcs"]]))
    owners = {}
    for entry, owner in targets.TARGETS:
        chosen = next((fn for fn in functions if entry == fn["vaddr"] or
                       entry in fn["block_pcs"]), None)
        require(chosen is not None and chosen["vaddr"] == owner,
                f"first owner changed for {entry:08x}")
        owners[owner] = chosen
    selected = [fn for fn in functions if fn["vaddr"] in owners]
    require(len(selected) == len(owners) == 5, "P23 owner set differs")
    sources = {}
    for fn in selected:
        name = Path(fn["ir_path"]).name
        path = meta_path.parent / name
        require(name not in sources and digest(path) == arm["ir_sha256"][name],
                "selected owner IR identity differs")
        sources[name] = path
    return metadata, selected, sources, native


def run_fixture(fixture, library, folder, case, log):
    command = [str(fixture), str(library), str(folder), str(case["entry"]),
               str(case["owner"]), str(case["reason"])]
    run = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         timeout=120, check=False)
    log.with_suffix(".stdout").write_bytes(run.stdout)
    log.with_suffix(".stderr").write_bytes(run.stderr)
    require(run.returncode == 0, f"offline replay failed: {log.name}")
    reader = csv.DictReader(io.StringIO(run.stdout.decode("ascii")))
    require(reader.fieldnames == list(COLUMNS), "offline receipt columns differ")
    rows = list(reader)
    require(len(rows) == 1, "offline receipt count differs")
    row = {k: int(v) for k, v in rows[0].items()}
    require(row["entry"] == case["entry"] and row["owner"] == case["owner"] and
            row["events"] == case["events"] and row["callbacks"] == 0 and
            row["exact"] == 1 and all(row[k] == 1 for k in targets.EQUALITY),
            "offline replay differs")
    return dict(row, command=command, stdout_sha256=targets.sha(run.stdout),
                stderr_sha256=targets.sha(run.stderr))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p22-prior", "generation", "guest-dir", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--jobs", type=int, default=6)
    args = parser.parse_args()
    summary = {"schema": "ee-offline-replay-v1", "error": None, "rows": [],
               "performance_accepted": False}
    created = False
    try:
        require(os.name == "nt" and 1 <= args.jobs <= 32,
                "P23 uses the authenticated Windows guest library and LLVM target")
        for key, value in vars(args).items():
            if isinstance(value, Path):
                setattr(args, key, value.resolve(strict=key != "out"))
        require(not Path(str(args.out) + ".zip").exists() and
                not any(args.out.is_relative_to(path) or path.is_relative_to(args.out)
                        for path in (args.generation, args.guest_dir, args.build_dir)),
                "output overlaps retained input or archive exists")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        root = Path(__file__).resolve().parents[1]
        source = host.git_identity(root)
        summary.update(source=source, p22_sha256=P22_SHA)
        corpus_dir = args.out / "corpus"
        receipt, corpus = restore_corpus(args.p22_prior, corpus_dir)
        summary["corpus"] = corpus
        retail = args.guest_dir / "guest-pgo-projected" / "use" / "game-translated.dll"
        require(digest(retail) == receipt["library_sha256"]["projected"],
                "retail guest DLL identity differs")
        metadata, functions, sources, native = select_modules(args.generation, receipt)
        summary["owner_modules"] = {name: digest(path) for name, path in sources.items()}
        config, _ = host_configuration(root, args.build_dir, args.out / "host-build")
        config += ["-DEE_HOST_RUNTIME_PGO=OFF", "-DEE_HOST_RUNTIME_IPO=OFF",
                   "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF"]
        cxx = Path(next(item.split("=", 1)[1] for item in config
                        if item.startswith("-DCMAKE_CXX_COMPILER="))).resolve(strict=True)
        clang = cxx.with_name("clang.exe")
        summary["compiler_sha256"] = {tool.name: digest(tool) for tool in (cxx, clang)}
        summary["compiler_version"] = subprocess.check_output([str(clang), "--version"], text=True)
        commands = {}
        summary["commands"] = commands

        def logged(command, name):
            command = list(map(str, command))
            commands[name] = command
            with (args.out / (name + ".log")).open("wb") as log:
                subprocess.run(command, stdout=log, stderr=subprocess.STDOUT,
                               timeout=900, check=True)

        logged(config, "configure")
        logged(["cmake", "--build", args.out / "host-build", "--target", "ee_offline_replay",
                "--parallel", args.jobs], "fixture-build")
        fixture = args.out / "ee_offline_replay.exe"
        shutil.copy2(args.out / "host-build" / fixture.name, fixture)
        summary["fixture_sha256"] = digest(fixture)

        # Qualify the fixture against the actual retail DLL before building
        # any candidate. This is the captured *admitted* entry, not a new
        # interrupt admission or device service boundary.
        def evaluate(arm, library):
            print("P23", arm, flush=True)
            for case in corpus["captures"]:
                name = f"{arm}-{case['entry']:08x}"
                folder = corpus_dir / f"entry-{case['entry']:08x}"
                row = run_fixture(fixture, library, folder, case, args.out / name)
                summary["rows"].append(dict(row, arm=arm, library_sha256=digest(library)))

        evaluate("retail-pgo", retail)
        # Link only the authenticated owning modules. Reuse the production
        # dispatcher generator and exactly its helper source list; selected
        # blocks are not cloned or assigned a different owner.
        source_root = root / "r5900"
        include = ["-I" + str(source_root / path) for path in ("include", "include/ee", "src/runtime")]
        helper_names = ("src/runtime/ee_memory.cpp", "src/runtime/ee_unaligned.cpp",
                        "src/runtime/ee_exceptions.cpp", "src/runtime/ee_vu0.cpp",
                        "src/ee/recompiled_functions.cpp", "src/ee/ee_dispatcher.cpp")
        helper_objects = []
        for index, name in enumerate(helper_names):
            obj = args.out / f"helper-{index}.obj"
            logged([cxx, "-std=c++23", "-O2", *include, "-c", source_root / name,
                    "-o", obj], f"helper-{index}")
            helper_objects.append(obj)
        dispatch_source = args.out / "dispatch.cpp"
        dispatch_source.write_text(link.build_dispatch_source(metadata, functions), encoding="utf-8")
        dispatch_obj = args.out / "dispatch.obj"
        logged([cxx, "-std=c++23", "-O2", *include, "-c", dispatch_source,
                "-o", dispatch_obj], "dispatch")
        ir_dir = args.out / "ir"
        ir_dir.mkdir()
        for name, path in sources.items():
            shutil.copy2(path, ir_dir / name)
            require(digest(ir_dir / name) == summary["owner_modules"][name], "staged IR differs")
        flags = ["-target", native["target_triple"], "-Wno-override-module"]
        if native["native_target"] is not None:
            flags += ["-march=" + native["native_target"]["cpu"]]
        summary["guest_compile_flags"] = flags
        for level in (0, 3):
            arm = f"O{level}"
            folder = args.out / arm
            folder.mkdir()

            def compile_one(name):
                obj = folder / (Path(name).stem + ".obj")
                logged([clang, *flags, f"-O{level}", "-c", ir_dir / name, "-o", obj],
                       f"{arm}-{Path(name).stem}")
                return obj

            with ThreadPoolExecutor(max_workers=args.jobs) as pool:
                objects = list(pool.map(compile_one, sorted(sources)))
            library = folder / "game-translated.dll"
            logged([cxx, "-std=c++23", "-O2", "-shared", *objects,
                    *helper_objects, dispatch_obj, "-o", library], f"{arm}-link")
            summary.setdefault("candidate_artifacts", {})[arm] = {
                p.name: digest(p) for p in folder.iterdir() if p.is_file()}
            evaluate(arm, library)
        require(len(summary["rows"]) == 24 and host.git_identity(root) == source and
                digest(retail) == receipt["library_sha256"]["projected"] and
                {name: digest(path) for name, path in sources.items()} == summary["owner_modules"] and
                targets.corpus(corpus_dir, receipt["library_sha256"]["projected"]) == corpus,
                "offline replay input changed or matrix incomplete")
        print("P23 24/24 exact offline comparisons", flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        summary["error"] = str(error)
        print("EE offline replay stopped:", error, file=sys.stderr)
    finally:
        if created:
            (args.out / "ee-offline-replay.json").write_text(
                json.dumps(summary, indent=2) + "\n", encoding="utf-8")
            with zipfile.ZipFile(str(args.out) + ".zip", "x", zipfile.ZIP_DEFLATED,
                                 compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file() and not path.is_relative_to(args.out / "host-build") and not \
                            path.is_relative_to(args.out / "corpus"):
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", str(args.out) + ".zip", flush=True)
    return 1 if summary["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
