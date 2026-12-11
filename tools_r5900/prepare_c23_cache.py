#!/usr/bin/env python3
"""Prepare or recover a C23 EE generation from the authenticated shared IR.

Native recovery and its translation-cache.json remain independent. The C23
active pointer is replaced only after a complete generation validates.
"""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

import link_native_objects as linker
import run_game
import shared_ee_ir as shared_ir
import verify_ir
from r5900_layout import canonical_ee, game_identity

SCHEMA = "ee-c23-active-v1"


def library_name(platform=None):
    """Return the isolated C23 runtime library name for the current host."""
    platform = sys.platform if platform is None else platform
    if platform == "win32":
        return "game.dll"
    if platform == "linux":
        return "game.so"
    raise ValueError(f"unsupported C23 cache platform: {platform}")


def cache_directory(work):
    # A sibling survives native recovery's replacement of the EE directory.
    return work.with_name(work.name + "-c23")


def active_generation(cache):
    pointer = cache / "active.json"
    if not pointer.exists():
        return None
    record = shared_ir.read_json(pointer)
    name = record.get("generation", "")
    if record.get("schema") != SCHEMA or not re.fullmatch(r"generation-[a-z0-9_]+", name):
        raise ValueError("invalid C23 active pointer")
    generation = cache / name
    if generation.is_symlink() or not generation.is_dir():
        raise ValueError("missing C23 active generation")
    return generation


def source_identity(elf, work, recomp, opt, converter, clang, cxx):
    metadata = work / "ir" / "ee_functions.json"
    if shared_ir.ir_directory(work) != metadata.parent:
        raise ValueError("C23 requires canonical shared IR")
    meta = shared_ir.read_json(metadata)
    if (meta.get("path_format") != "manifest-relative-v1" or
            shared_ir.elf_path(meta, metadata.parent) != elf or
            run_game.elf_entry(elf) not in run_game.covered_pcs(meta)):
        raise ValueError("C23 source ELF or metadata mismatch")
    hashes = run_game.hash_ir_modules(metadata.parent, meta["functions"],
                                      require_owned_directory=True)
    sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
    if not shared_ir.active(metadata):
        raise ValueError("C23 requires verified shared IR provenance; prepare native source first")
    shared_ir.current_state(metadata, sources, hashes)
    name, elf_id = game_identity(elf)
    if elf_id["sha256"] != sources["ELF"]:
        raise ValueError("ELF changed during source validation")
    _, _, _, objects = verify_ir.c23_tool_identity(opt, converter, clang)
    identity = {
        "schema": SCHEMA, "architecture": "r5900-ee", "backend": "c23",
        "elf_key": name, "elf_identity": elf_id,
        "metadata_sha256": verify_ir.file_digest(metadata),
        "ir_hashes": hashes, "ir_sources": sources,
        "native_inputs": run_game.translation_inputs(elf, recomp, run_game.SOURCE_DIR),
        "object_identity": objects,
        "link_identity": linker.link_toolchain_identity(cxx, data_dispatch=False),
        "orchestrator_sha256": verify_ir.file_digest(__file__),
    }
    return metadata, identity


def validate_generation(generation, metadata, identity):
    if generation.is_symlink() or not generation.is_dir():
        raise ValueError("invalid C23 generation directory")
    receipt = shared_ir.read_json(generation / "generation.json")
    if receipt.get("identity") != identity:
        raise ValueError("C23 generation identity mismatch")
    objects = generation / "objects"
    rows, digest = verify_ir.c23_cache_rows(objects, identity["object_identity"])
    if digest != receipt.get("objects_sha256"):
        raise ValueError("C23 generation object receipt mismatch")
    linker.load_inputs(metadata, objects, "c23")
    if {Path(path).name: row["ir_sha256"] for path, row in rows.items()} != identity["ir_hashes"]:
        raise ValueError("C23 generation IR inventory mismatch")
    library = generation / "link" / library_name()
    link_receipt = library.with_suffix(library.suffix + ".link.json")
    linked = shared_ir.read_json(link_receipt)
    if (verify_ir.file_digest(link_receipt) != receipt.get("link_sha256") or
            linked.get("complete") is not True or linked.get("backend") != "c23" or
            linked.get("object_manifest_sha256") != digest or
            linked.get("object_count") != len(rows) or
            linked.get("function_count") != len(rows) or
            linked.get("library_size_bytes") != library.stat().st_size or
            linked.get("library_sha256") != verify_ir.file_digest(library)):
        raise ValueError("C23 generation linked library mismatch")
    return library


def activate(cache, generation):
    shared_ir.write_json(cache / "active.json",
                         {"schema": SCHEMA, "generation": generation.name})


def prepare(elf, work, recomp, converter, clang, cxx, opt, jobs,
            *, check=False, recover=None, live_identity=None):
    library = library_name()
    elf = elf.resolve(strict=True)
    work = canonical_ee(elf, work, claim=not check)
    cache = cache_directory(work)
    if cache.is_symlink():
        raise ValueError("C23 cache directory cannot be a symlink")
    with shared_ir.ir_lock(work):
        metadata, identity = source_identity(elf, work, recomp, opt, converter, clang, cxx)
        if live_identity is not None:
            # Only metadata and the exact IR inventory may advance during
            # live discovery; all ELF, ABI, compiler and linker inputs stay fixed.
            if any(identity[key] != value for key, value in live_identity.items()
                   if key not in ("metadata_sha256", "ir_hashes")):
                raise ValueError("C23 live toolchain or source identity changed")
            if any(identity["ir_hashes"].get(name) != digest
                   for name, digest in live_identity["ir_hashes"].items()):
                raise ValueError("C23 live discovery changed existing IR")
        if recover is not None:
            if not re.fullmatch(r"generation-[a-z0-9_]+", recover):
                raise ValueError("invalid recovery generation name")
            candidate = cache / recover
            library = validate_generation(candidate, metadata, identity)
            _, current = source_identity(elf, work, recomp, opt, converter, clang, cxx)
            if current != identity:
                raise ValueError("C23 source or toolchain changed before recovery")
            activate(cache, candidate)
            return library
        try:
            previous = active_generation(cache)
        except (OSError, ValueError, KeyError, TypeError):
            if check:
                raise
            previous = None
        if previous is not None:
            try:
                return validate_generation(previous, metadata, identity)
            except (OSError, ValueError, KeyError, TypeError):
                if check:
                    raise
        elif check:
            raise ValueError("no active C23 generation")
        cache.mkdir(parents=True, exist_ok=True)
        reuse = None
        if previous is not None:
            try:
                prior_receipt = shared_ir.read_json(previous / "generation.json")
                old = prior_receipt["identity"]
                if (old["elf_identity"] == identity["elf_identity"] and
                        old["elf_key"] == identity["elf_key"] and
                        old["architecture"] == identity["architecture"] and
                        shared_ir.matching_sources(old["ir_sources"], identity["ir_sources"])):
                    _, old_digest = verify_ir.c23_cache_rows(
                        previous / "objects", identity["object_identity"])
                    if old_digest == prior_receipt.get("objects_sha256"):
                        reuse = previous / "objects"
            except (OSError, ValueError, KeyError, TypeError):
                pass
        append_only = live_identity is not None
        if append_only and reuse is None:
            raise ValueError("C23 live expansion requires a verified previous object inventory")
        generation = Path(tempfile.mkdtemp(prefix="generation-", dir=cache))
        try:
            files = sorted(str(metadata.parent / name) for name in identity["ir_hashes"])
            if append_only:
                prior, _ = verify_ir.c23_cache_rows(reuse, identity["object_identity"])
                if any(identity["ir_hashes"].get(Path(path).name) != row["ir_sha256"]
                       for path, row in prior.items()):
                    raise ValueError("C23 live prior object inventory is not a verified prefix")
                files = [path for path in files if path not in prior]
                if not files:
                    raise ValueError("C23 live expansion produced no new objects")
            verify_ir.emit_c23_objects(files, generation / "objects", opt, converter, clang,
                                      previous=reuse, append_only=append_only, jobs=jobs)
            library_path = generation / "link" / library
            try:
                subprocess.run([sys.executable, str(Path(__file__).with_name("link_native_objects.py")),
                                str(metadata), str(generation / "objects"), str(library_path),
                                "--backend=c23", "--cxx", cxx], check=True)
            except (OSError, subprocess.SubprocessError):
                print("C23 failure stage: linking", file=sys.stderr, flush=True)
                raise
            receipt = {
                "identity": identity,
                "objects_sha256": verify_ir.file_digest(generation / "objects" / "objects-c23.json"),
                "link_sha256": verify_ir.file_digest(
                    library_path.with_suffix(library_path.suffix + ".link.json")),
            }
            shared_ir.write_json(generation / "generation.json", receipt)
            # Reauthenticate source and tool inputs before the single pointer commit.
            _, current = source_identity(elf, work, recomp, opt, converter, clang, cxx)
            if current != identity:
                raise ValueError("C23 source or toolchain changed before promotion")
            validate_generation(generation, metadata, current)
            activate(cache, generation)
        except BaseException:
            # Keep an already-published generation if interrupted after activation.
            try:
                published = active_generation(cache) == generation
            except (OSError, ValueError, KeyError, TypeError):
                published = False
            if not published:
                shutil.rmtree(generation, ignore_errors=True)
            raise
        return generation / "link" / library


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--work-dir", type=Path)
    parser.add_argument("--ee-recomp", type=Path, required=True)
    parser.add_argument("--llvm-to-c", type=Path, required=True)
    parser.add_argument("--clang", required=True)
    parser.add_argument("--cxx", default="c++")
    parser.add_argument("--emit-opt", type=int, choices=range(4), default=2)
    parser.add_argument("--emit-jobs", type=int, choices=range(1, 33), default=8)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check-active", action="store_true")
    mode.add_argument("--recover-generation")
    args = parser.parse_args()
    try:
        library = prepare(args.elf, args.work_dir, args.ee_recomp.resolve(strict=True),
                          args.llvm_to_c, args.clang, args.cxx, args.emit_opt, args.emit_jobs,
                          check=args.check_active, recover=args.recover_generation)
        print(f"Verified active C23 EE library: {library}")
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as exc:
        print(f"C23 cache preparation refused: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
