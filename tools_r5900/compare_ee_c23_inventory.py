#!/usr/bin/env python3
"""Compare complete production EE ELF inventories and linked guest libraries."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import time

from audit_c23_inventory import digest, measure as gnu_measure
import link_native_objects as linker
import run_game
import shared_ee_ir as shared_ir
from r5900_layout import game_identity
from ee_ownership_binary import native_executable_sections

TOOLS = Path(__file__).resolve().parent


def measure_stage(command, log, timeout):
    if sys.platform == "linux":
        return gnu_measure(command, log, timeout)
    started = time.monotonic()
    try:
        result = subprocess.run(command, capture_output=True, text=True,
                                errors="replace", timeout=timeout, check=False)
        code, stdout, stderr = result.returncode, result.stdout, result.stderr
    except subprocess.TimeoutExpired as exc:
        code = 124
        stdout = exc.stdout.decode("utf-8", errors="replace") if isinstance(exc.stdout, bytes) else (exc.stdout or "")
        stderr = exc.stderr.decode("utf-8", errors="replace") if isinstance(exc.stderr, bytes) else (exc.stderr or "")
        stderr += "\nComparison stage timed out"
    elapsed = time.monotonic() - started
    log.write_text(stdout + "\n--- stderr ---\n" + stderr, encoding="utf-8")
    return {"exit_code": code, "seconds": elapsed, "peak_rss_kib": None}, stdout, stderr


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--ee-recomp", required=True, type=Path)
    parser.add_argument("--llvm-to-c", required=True, type=Path)
    parser.add_argument("--clang", required=True)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--opt", type=int, choices=range(4), default=2)
    parser.add_argument("--jobs", type=int, choices=range(1, 33), default=2)
    parser.add_argument("--timeout", type=int, default=3600)
    args = parser.parse_args()
    report = None
    try:
        if sys.platform not in ("linux", "win32"):
            raise ValueError("production comparison currently supports Linux and Windows x64")
        if sys.platform == "linux" and not Path("/usr/bin/time").is_file():
            raise ValueError("Linux production comparison requires GNU time")
        if args.timeout < 1:
            raise ValueError("timeout must be positive")
        elf, recomp, converter = (p.resolve(strict=True) for p in
                                   (args.elf, args.ee_recomp, args.llvm_to_c))
        compiler = shutil.which(args.clang)
        if not compiler:
            raise ValueError("Clang executable not found")
        clang = Path(compiler).absolute()
        out = args.out.resolve()
        if args.out.is_symlink() or out.exists():
            raise ValueError("comparison requires a fresh output")
        if any(out in p.parents or p in out.parents for p in (elf, recomp, converter, clang)):
            raise ValueError("output overlaps an input")
        elf_key, elf_id = game_identity(elf)
        identity = run_game.translation_inputs(elf, recomp, run_game.SOURCE_DIR)
        sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
        initial = {"elf": digest(elf), "recompiler": digest(recomp),
                   "converter": digest(converter), "clang": digest(clang)}
        report = {"schema": "ee-production-c23-comparison-v1", "complete": False,
                  "elf_key": elf_key, "elf_identity": elf_id, "input_hashes": initial,
                  "opt": args.opt, "jobs": args.jobs, "stages": {}, "backends": {}}
        out.mkdir(parents=True)
        start = time.monotonic()

        def stage(name, command):
            metrics, _, stderr = measure_stage(command, out / (name + ".log"), args.timeout)
            report["stages"][name] = metrics
            if metrics["exit_code"]:
                raise ValueError(f"{name} failed: {stderr.strip()}; see {name}.log")

        ir = out / "ir"
        # No --function or --max-functions: use the full production
        # discovery pass. Both backends consume this same physical IR.
        stage("discovery", [recomp, elf, ir])
        meta_path = ir / "ee_functions.json"
        shared_ir.normalize_metadata(meta_path, elf)
        metadata = shared_ir.read_json(meta_path)
        hashes = run_game.hash_ir_modules(ir, metadata["functions"], require_owned_directory=True)
        count = len(hashes)
        if (count != len(metadata["functions"]) or
                count != metadata["function_count"] or
                set(hashes) != {p.name for p in ir.glob("*.ll")}):
            raise ValueError("discovery and emitted module inventories differ")
        if run_game.elf_entry(elf) not in run_game.covered_pcs(metadata):
            raise ValueError("entry missing from full discovery")
        report.update(module_count=count, discovered_functions=metadata.get("functions_discovered"),
                      unique_guest_pcs=len(run_game.covered_pcs(metadata)),
                      metadata_sha256=digest(meta_path),
                      ir_bytes=sum((ir / name).stat().st_size for name in hashes),
                      ir_hashes=hashes)
        common = [sys.executable, TOOLS / "verify_ir.py", str(ir / "*.ll"),
                  f"--emit-opt={args.opt}", f"--jobs={args.jobs}"]
        manifests = {}
        for backend in ("llvm", "c23"):
            objects = out / backend / "objects"
            command = [*common, f"--emit-dir={objects}"]
            if backend == "c23":
                command += [f"--llvm-to-c={converter}", f"--clang={clang}"]
            stage(backend + "_emit", command)
            receipt = objects / ("objects.json" if backend == "llvm" else "objects-c23.json")
            manifest = shared_ir.read_json(receipt)
            rows = {Path(row["input"]).name: row for row in manifest["objects"]}
            if (not manifest["complete"] or len(rows) != count or
                    len(manifest["objects"]) != count or manifest["object_count"] != count or
                    {name: row["ir_sha256"] for name, row in rows.items()} != hashes):
                raise ValueError(f"incomplete or changed {backend} object inventory")
            manifests[backend] = rows
            linker.load_inputs(meta_path, objects, backend)
            library = out / backend / "link" / ("game.dll" if sys.platform == "win32" else "game.so")
            stage(backend + "_link", [sys.executable, TOOLS / "link_native_objects.py",
                                      meta_path, objects, library, f"--backend={backend}"])
            linked = shared_ir.read_json(
                library.with_suffix(library.suffix + ".link.json"))
            if (not linked["complete"] or linked["backend"] != backend or
                    linked["function_count"] != count or linked["object_count"] != count or
                    linked["library_sha256"] != digest(library) or
                    linked["library_size_bytes"] != library.stat().st_size):
                raise ValueError(f"invalid {backend} linked library receipt")
            report["backends"][backend] = {
                "object_manifest_sha256": digest(receipt),
                "object_bytes": sum(row["size_bytes"] for row in rows.values()),
                "object_executable_bytes": sum(native_executable_sections(
                    (objects / row["object"]).read_bytes())[0] for row in rows.values()),
                "library_bytes": library.stat().st_size,
                "library_executable_bytes": native_executable_sections(library.read_bytes())[0],
                "library_sha256": digest(library),
                "generated_c_bytes": (sum((objects / row["c_source"]).stat().st_size
                                          for row in rows.values()) if backend == "c23" else None),
                "emission_identity": {key: value for key, value in manifest.items()
                                      if key not in ("objects",)},
            }

        for name in hashes:
            if sorted(manifests["llvm"][name]["defined_symbols"]) != sorted(
                    manifests["c23"][name]["defined_symbols"]):
                raise ValueError(f"defined symbols differ: {name}")
        if (initial != {"elf": digest(elf), "recompiler": digest(recomp),
                        "converter": digest(converter), "clang": digest(clang)} or
                identity != run_game.translation_inputs(elf, recomp, run_game.SOURCE_DIR) or
                sources != run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) or
                hashes != run_game.hash_ir_modules(ir, metadata["functions"], require_owned_directory=True) or
                report["metadata_sha256"] != digest(meta_path)):
            raise ValueError("comparison inputs changed")
        baseline, alternate = (report["backends"][name] for name in ("llvm", "c23"))
        report["c23_delta_bytes"] = {key: alternate[key] - baseline[key] for key in
                                     ("object_bytes", "object_executable_bytes",
                                      "library_bytes", "library_executable_bytes")}
        report["complete"] = True
        report["wall_seconds"] = time.monotonic() - start
        report["limitations"] = ["full static discovery, not exhaustive dynamic reachability",
                                 "native production llvmlite versus C23 Clang, not identical pipelines",
                                 "GNU time peak RSS is not aggregate simultaneous memory",
                                 "size and compilation measurements do not prove execution parity"]
        print(f"Production EE comparison: {count}/{count} modules; "
              f"LLVM={baseline['library_bytes']} bytes C23={alternate['library_bytes']} bytes")
    except (OSError, ValueError, KeyError, TypeError, RuntimeError) as exc:
        if report is not None:
            report["error"] = str(exc)
        print(f"EE production comparison refused: {exc}", file=sys.stderr)
        return 1
    finally:
        if report is not None:
            (out / "comparison.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
