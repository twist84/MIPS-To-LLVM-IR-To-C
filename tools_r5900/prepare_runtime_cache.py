#!/usr/bin/env python3
"""Prepare one active EE translation and native cache without profile copies."""
import argparse
import subprocess
import sys
from pathlib import Path

import build_optimized_cache as optimized
import run_game
import shared_ee_ir as shared_ir
from r5900_layout import canonical_ee


def prepare(elf, build, config, work, opt, jobs, *, existing_only=False, functions="all"):
    elf = elf.resolve(strict=True)
    work = canonical_ee(elf, work)
    build = build.resolve()
    with shared_ir.ir_lock(work):
        metadata = work / "ir" / "ee_functions.json"
        cache = work / "translation-cache.json"
        if not metadata.is_file():
            if existing_only or cache.exists() or any((work / "ir").glob("*.ll")):
                raise ValueError("missing verified EE inventory; recover it explicitly")
            result = run_game.main([
                str(elf), "--build-dir", str(build), "--config", config,
                "--work-dir", str(work), f"--emit-opt={opt}", f"--emit-jobs={jobs}",
                f"--functions={functions}", "--link-only",
            ])
            if result != 0:
                raise ValueError("initial EE translation failed")
            return

        if shared_ir.ir_directory(work) != metadata.parent:
            raise ValueError("canonical cache cannot reference an external IR directory")
        root = run_game.SOURCE_DIR
        recomp = run_game.native_executable(build, "ee_recomp", config)
        inputs = run_game.translation_inputs(elf, recomp, root)
        sources = run_game.ir_generation_inputs(elf, root, recomp)
        source_opt = 0
        if cache.is_file() and not shared_ir.active(metadata):
            source_opt = shared_ir.read_json(cache).get("emit_opt", 0)
        metadata, hashes = optimized.validate_source_ir(elf, work, source_opt, sources)
        name = ("game-translated.dll" if sys.platform == "win32" else
                "libgame-translated.dylib" if sys.platform == "darwin" else
                "libgame-translated.so")
        library = work / name
        try:
            run_game.validate_translation_cache(cache, inputs, opt, metadata, library,
                                                ir_sources=sources, verified_ir_hashes=hashes)
            if not (work / "objects" / "objects.json").is_file():
                raise ValueError("native object manifest missing")
            print(f"Reusing verified O{opt} EE cache: {work}", flush=True)
            return
        except (OSError, ValueError, KeyError, TypeError):
            pass
        # A profile change invalidates the existing object manifest. The
        # incremental emitter only reuses objects with matching LLVM, IR,
        # optimisation and native target identities; no second cache is made.
        run_game.build_linked_library(root, work, metadata, work / "objects",
                                      library, opt, emit_jobs=jobs)
        run_game.write_translation_cache(cache, inputs, opt, metadata, library, sources)
        run_game.validate_translation_cache(cache, inputs, opt, metadata, library,
                                            ir_sources=sources, verified_ir_hashes=hashes)
        print(f"Prepared active O{opt} EE cache: {work}", flush=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--config", default="Release")
    parser.add_argument("--work-dir", type=Path, default=None)
    parser.add_argument("--emit-opt", type=int, choices=range(6), default=0)
    parser.add_argument("--emit-jobs", type=int, choices=range(1, 33), default=8)
    parser.add_argument("--functions", choices=("all", "entry"), default="all")
    parser.add_argument("--existing-only", action="store_true")
    args = parser.parse_args(argv)
    try:
        prepare(args.elf, args.build_dir, args.config, args.work_dir, args.emit_opt,
                args.emit_jobs, existing_only=args.existing_only, functions=args.functions)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"EE cache preparation refused: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
