#!/usr/bin/env python3
"""Parse/verify generated LLVM IR and optionally emit native host objects.

Examples:
  python3 tools/verify_ir.py 'out/*.ll'
  python3 tools/verify_ir.py 'out/*.ll' --emit
  python3 tools/verify_ir.py 'out/*.ll' --emit-dir=out/objects --emit-opt=0
  python3 tools/verify_ir.py 'out/*.ll' --emit-dir=out/objects-ir-o2 --emit-opt=4
  python3 tools/verify_ir.py 'out/*.ll' --emit-dir=out/c23 --emit-opt=2 --llvm-to-c=/path/to/llvm_to_c --clang=clang-22
  python3 tools/verify_ir.py 'out/*.ll' --emit-dir=out/objects --emit-opt=0 --incremental --jobs=4
  python3 tools/verify_ir.py out/NEW1.ll out/NEW2.ll --emit-dir=out/objects --emit-opt=0 --incremental --append-only
  C23 incremental/append-only requires --reuse-c23=OLD and a fresh --emit-dir.

With --incremental, an existing object is reused only if its source IR
SHA-256, emitted object SHA-256, target triple, LLVM version and optimization
level all match. Each object and the complete manifest are written atomically.
With --incremental --append-only, the arguments MUST name only new modules.
Existing objects are trusted from an earlier validated full manifest, without
re-hashing old IR or objects. The linker still SHA-256 verifies every object,
and stale/incompatible manifests are rejected. Failed appends do not replace
the previous complete manifest. Separate worker processes (not threads)
provide safe concurrent LLVM emission.
"""
import collections
from concurrent.futures import ProcessPoolExecutor, as_completed
from contextlib import nullcontext
import glob
import hashlib
import heapq
import json
import multiprocessing
import os
import re
import shutil
import subprocess
import tempfile
import sys
import time
from pathlib import Path

import llvmlite.binding as llvm

_tools_path = str(Path(__file__).resolve().parent)
if _tools_path not in sys.path:
    sys.path.insert(0, _tools_path)
import recovery_metrics as metrics


_worker_machines = {}

# Profile 4 is not a backend O4 level: it is the LLVM default O2
# middle-end pipeline followed by O2 machine code generation.
IR_PIPELINE_PROFILE = 4
HOST_NATIVE_PROFILE = 5
IR_PIPELINE_ID = "llvm-default-O2-v1"
HOST_NATIVE_PIPELINE_ID = "llvm-vu0-fmac-selective-O2-v1"
# Match an actual call to a specialized VU0 FMAC helper, not the generic
# helper definitions also present in modules that never execute VU0.
_VU0_FMAC_CALL = re.compile(rb"\bcall i32 @ee_vu0_ir_fmac_s[0-9][^\s(]*\(")
# Bound process-local LLVM/allocator retention during whole-image builds.
IR_PIPELINE_WORKER_MODULES = 128


def ir_pipeline_id(profile):
    if profile == IR_PIPELINE_PROFILE:
        return IR_PIPELINE_ID
    if profile == HOST_NATIVE_PROFILE:
        return HOST_NATIVE_PIPELINE_ID
    return None


def uses_ir_pipeline(profile, raw_ir):
    return (profile == IR_PIPELINE_PROFILE or
            (profile == HOST_NATIVE_PROFILE and _VU0_FMAC_CALL.search(raw_ir) is not None))


def backend_opt(profile):
    return 2 if profile in (IR_PIPELINE_PROFILE, HOST_NATIVE_PROFILE) else profile


def native_target_identity(profile):
    """Exact host CPU feature provenance for nonportable guest objects."""
    if profile != HOST_NATIVE_PROFILE:
        return None
    return {
        "cpu": llvm.get_host_cpu_name(),
        "features": llvm.get_host_cpu_features().flatten(),
        "triple": llvm.get_default_triple(),
        "llvm_version": ".".join(map(str, llvm.llvm_version_info)),
    }


def optimize_guest_ir(module, target_machine):
    """Optimize a parsed, host-targeted module, never its source .ll file."""
    # LLVM bindings have used different names for the size tuning
    # argument. O2 with the default size level (zero) needs only speed.
    with llvm.create_pipeline_tuning_options(2) as tuning:
        with llvm.create_pass_builder(target_machine, tuning) as builder:
            with builder.getModulePassManager() as passes:
                passes.run(module, builder)
    module.verify()


def write_atomic(path, data):
    temporary = path.with_name(path.name + ".tmp")
    try:
        temporary.write_bytes(data)
        temporary.replace(path)
    finally:
        if temporary.exists():
            temporary.unlink()


def get_target_machine(emit_opt, target_triple):
    key = (emit_opt, target_triple)
    if key not in _worker_machines:
        llvm.initialize_native_target()
        llvm.initialize_native_asmprinter()
        target = llvm.Target.from_triple(target_triple)
        identity = native_target_identity(emit_opt)
        tuning = ({"cpu": identity["cpu"], "features": identity["features"]}
                  if identity is not None else {})
        _worker_machines[key] = target.create_target_machine(
            opt=backend_opt(emit_opt), reloc="pic", codemodel="default", **tuning
        )
    return _worker_machines[key]


def preflight_ir_pipeline(target_triple, profile=IR_PIPELINE_PROFILE):
    """Check the installed LLVM pipeline before creating objects or workers."""
    machine = get_target_machine(profile, target_triple)
    with llvm.create_context() as context, llvm.parse_assembly("""
define i32 @ee_pipeline_probe(i32 %x) {
entry:
  %slot = alloca i32
  store i32 %x, ptr %slot
  %value = load i32, ptr %slot
  ret i32 %value
}
""", context=context) as module:
        module.triple = target_triple
        module.data_layout = str(machine.target_data)
        module.verify()
        optimize_guest_ir(module, machine)
        if "alloca" in str(module):
            raise RuntimeError("LLVM O2 pipeline did not promote the probe stack slot")
        if not machine.emit_object(module):
            raise RuntimeError("LLVM O2 pipeline probe emitted no object")


def compile_module(filename, emit_opt, emit_dir, target_triple):
    started = time.monotonic()
    verification = emission = io_hashing = 0.0
    try:
        ir_bytes = Path(filename).read_bytes()
        io_hashing += time.monotonic() - started
        verify_started = time.monotonic()
        # The global LLVM context may retain uniqued types/metadata across
        # thousands of modules. Release each optimized module and its
        # private context before processing the next input.
        use_pipeline = uses_ir_pipeline(emit_opt, ir_bytes)
        context_scope = (llvm.create_context() if use_pipeline else nullcontext(None))
        with context_scope as context, llvm.parse_assembly(
                ir_bytes.decode("utf-8"), context=context) as module:
            module.verify()
            verification += time.monotonic() - verify_started
            entry = None
            object_size = 0
            if emit_opt is not None:
                target_machine = get_target_machine(emit_opt, target_triple)
                # The MIPS/Windows-targeted guest IR must be emitted for the
                # current host, not the ELF's guest address-space layout.
                verify_started = time.monotonic()
                module.triple = target_triple
                module.data_layout = str(target_machine.target_data)
                module.verify()
                verification += time.monotonic() - verify_started
                emit_started = time.monotonic()
                if use_pipeline:
                    optimize_guest_ir(module, target_machine)
                object_data = target_machine.emit_object(module)
                emission += time.monotonic() - emit_started
                object_size = len(object_data)
                if emit_dir is not None:
                    io_started = time.monotonic()
                    object_name = Path(filename).stem + ".o"
                    write_atomic(Path(emit_dir) / object_name, object_data)
                    entry = {
                        "input": str(Path(filename)),
                        "object": object_name,
                        "size_bytes": object_size,
                        "sha256": hashlib.sha256(object_data).hexdigest(),
                        "ir_sha256": hashlib.sha256(ir_bytes).hexdigest(),
                        "defined_symbols": [
                            fn.name for fn in module.functions if not fn.is_declaration
                        ],
                    }
                    io_hashing += time.monotonic() - io_started
        return {
            "worker_stages": {"ir_parse_verify_worker_seconds": verification,
                              "native_emit_worker_seconds": emission,
                              "object_io_hash_worker_seconds": io_hashing},
            "valid": True, "entry": entry, "object_size": object_size,
            "elapsed": time.monotonic() - started, "filename": filename,
        }
    except Exception as exc:
        return {
            "valid": False, "error": str(exc),
            "elapsed": time.monotonic() - started, "filename": filename,
        }


def compile_module_job(args):
    return compile_module(*args)


def input_path(value, emit_dir, manifest):
    path = Path(value)
    if manifest.get("path_format") == "manifest-relative-v1":
        return str((emit_dir / path).resolve())
    return str(path.resolve())


def relative_input(filename, emit_dir):
    try:
        return Path(os.path.relpath(Path(filename).resolve(), emit_dir.resolve())).as_posix()
    except ValueError:
        return str(Path(filename).resolve())


def cached_objects(emit_dir, emit_opt, target_triple, filenames):
    manifest_path = emit_dir / "objects.json"
    if not manifest_path.is_file():
        return {}
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        if (
            not manifest.get("complete")
            or manifest.get("optimization_level") != emit_opt
            or manifest.get("backend_optimization_level", backend_opt(emit_opt)) != backend_opt(emit_opt)
            or manifest.get("ir_pipeline") != ir_pipeline_id(emit_opt)
            or manifest.get("native_target") != native_target_identity(emit_opt)
            or manifest.get("target_triple") != target_triple
            or manifest.get("llvm_version") != ".".join(map(str, llvm.llvm_version_info))
        ):
            return {}
        entries = manifest.get("objects")
        if not isinstance(entries, list) or len(entries) != len({
            item.get("input") for item in entries if isinstance(item, dict)
        }):
            return {}
        by_input = {input_path(item["input"], emit_dir, manifest): item for item in entries}
        if len(by_input) != len(entries):
            return {}
        reused = {}
        for filename in filenames:
            item = by_input.get(filename)
            if not isinstance(item, dict):
                continue
            object_name = Path(filename).stem + ".o"
            if item.get("object") != object_name:
                continue
            if not isinstance(item.get("defined_symbols"), list):
                continue
            if item.get("ir_sha256") != hashlib.sha256(Path(filename).read_bytes()).hexdigest():
                continue
            output_path = emit_dir / object_name
            if not output_path.is_file():
                continue
            object_data = output_path.read_bytes()
            if item.get("size_bytes") != len(object_data):
                continue
            if item.get("sha256") != hashlib.sha256(object_data).hexdigest():
                continue
            reused[filename] = item
        return reused
    except (OSError, ValueError, KeyError, TypeError):
        # A malformed or old manifest is a cache miss, never trusted.
        return {}


def append_cached_objects(emit_dir, emit_opt, target_triple, new_files):
    """Validate manifest structure without reopening 7K+ old IR/object files.

    This mode is only used in-process after run_game has verified the prior
    translation provenance. The native linker validates EVERY object's
    SHA-256 before linking, including the cached ones.
    """
    manifest_path = emit_dir / "objects.json"
    if not manifest_path.is_file():
        raise ValueError("append-only requires a complete existing objects.json")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if (manifest.get("complete") is not True or
        manifest.get("optimization_level") != emit_opt or
        manifest.get("backend_optimization_level", backend_opt(emit_opt)) != backend_opt(emit_opt) or
        manifest.get("ir_pipeline") != ir_pipeline_id(emit_opt) or
        manifest.get("native_target") != native_target_identity(emit_opt) or
        manifest.get("target_triple") != target_triple or
        manifest.get("llvm_version") != ".".join(map(str, llvm.llvm_version_info))):
        raise ValueError("append-only object manifest is stale or incompatible")
    entries = manifest.get("objects")
    if (not isinstance(entries, list) or not entries or
        manifest.get("input_module_count") != len(entries) or
        manifest.get("object_count") != len(entries)):
        raise ValueError("append-only object manifest is incomplete")

    old = {}
    objects = set()
    size_sum = 0
    for item in entries:
        if not isinstance(item, dict):
            raise ValueError("invalid cached object entry")
        filename = item.get("input")
        if isinstance(filename, str) and filename:
            filename = input_path(filename, emit_dir, manifest)
        obj = item.get("object")
        size = item.get("size_bytes")
        symbols = item.get("defined_symbols")
        if (not isinstance(filename, str) or not filename or
            not isinstance(obj, str) or obj != Path(filename).stem + ".o" or
            not isinstance(size, int) or size < 1 or
            not isinstance(symbols, list) or not symbols or
            not all(isinstance(sym, str) and sym for sym in symbols) or
            not all(isinstance(item.get(key), str) and
                    re.fullmatch(r"[0-9a-f]{64}", item[key])
                    for key in ("sha256", "ir_sha256")) or
            filename in old or obj in objects):
            raise ValueError("duplicate or malformed cached object entry")
        old[filename] = item
        objects.add(obj)
        size_sum += size
    if manifest.get("object_bytes") != size_sum:
        raise ValueError("cached object byte count does not match manifest")

    for filename in new_files:
        obj = Path(filename).stem + ".o"
        if filename in old or obj in objects:
            raise ValueError(f"append-only cannot replace an existing object: {filename}")
    return old


def file_digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def c23_runtime_abi_digest(source_root):
    """Conservatively fingerprint the in-tree runtime ABI/header closure."""
    source_root = Path(source_root).resolve(strict=True)
    if not (source_root / "include" / "ee" / "ee_runtime.h").is_file():
        raise ValueError("C23 runtime ABI headers are unavailable")
    digest = hashlib.sha256()
    for directory in ("include", "src/runtime", "src/ee"):
        for path in sorted((source_root / directory).rglob("*")):
            if path.is_file() and path.suffix in (".h", ".hpp", ".inl"):
                digest.update(path.relative_to(source_root).as_posix().encode("utf-8"))
                digest.update(b"\0")
                digest.update(bytes.fromhex(file_digest(path)))
    return digest.hexdigest()


def c23_header_digest(compiler, flags):
    # Match the fixed generated-C include set. Include macro definitions and
    # expanded header text, not merely the compiler's resource directory.
    probe = b"#include <stdint.h>\n#include <stdbool.h>\n#include <string.h>\n#include <limits.h>\n#include <stddef.h>\n"
    preprocessed = subprocess.check_output(
        [str(compiler), *flags, "-E", "-P", "-dD", "-x", "c", "-"], input=probe)
    return hashlib.sha256(preprocessed).hexdigest()


def c23_cache_rows(directory, identity):
    if (directory / "objects.json").exists():
        raise ValueError("C23 reuse refuses a native or ambiguous inventory")
    receipt = directory / "objects-c23.json"
    raw = receipt.read_bytes()
    manifest = json.loads(raw)
    if (manifest.get("complete") is not True or
            manifest.get("path_format") != "manifest-relative-v1" or
            any(manifest.get(key) != value for key, value in identity.items())):
        raise ValueError("C23 cache identity mismatch")
    rows = manifest.get("objects")
    if (not isinstance(rows, list) or not rows or
            manifest.get("object_count") != len(rows) or
            manifest.get("input_module_count") != len(rows)):
        raise ValueError("C23 cache inventory incomplete")
    by_input = {}
    names = set()
    for row in rows:
        if not isinstance(row, dict) or not isinstance(row.get("input"), str):
            raise ValueError("malformed C23 cache row")
        path = input_path(row["input"], directory, manifest)
        stem = Path(path).stem
        symbols = row.get("defined_symbols")
        if (path in by_input or stem in names or
                row.get("object") != stem + ".o" or
                row.get("c_source") != "c/" + stem + ".c" or
                not isinstance(row.get("size_bytes"), int) or row["size_bytes"] <= 0 or
                not isinstance(symbols, list) or
                not all(isinstance(symbol, str) and symbol for symbol in symbols) or
                not all(re.fullmatch(r"[0-9a-f]{64}", str(row.get(key, "")))
                        for key in ("ir_sha256", "c_sha256", "sha256"))):
            raise ValueError("malformed or duplicate C23 cache row")
        by_input[path] = row
        names.add(stem)
    if manifest.get("object_bytes") != sum(row["size_bytes"] for row in rows):
        raise ValueError("C23 cache object byte count mismatch")
    return by_input, hashlib.sha256(raw).hexdigest()


def copy_c23_cache_row(filename, row, previous, stage, destination):
    """Copy only authenticated artifacts; do not modify the previous generation."""
    source = previous / row["c_source"]
    obj = previous / row["object"]
    new_source = stage / row["c_source"]
    new_obj = stage / row["object"]
    try:
        if (file_digest(filename) != row["ir_sha256"] or
                file_digest(source) != row["c_sha256"] or
                obj.stat().st_size != row["size_bytes"] or
                file_digest(obj) != row["sha256"]):
            return None
        shutil.copyfile(source, new_source)
        shutil.copyfile(obj, new_obj)
        if (file_digest(new_source) != row["c_sha256"] or
                file_digest(new_obj) != row["sha256"]):
            return None
        return dict(row, input=relative_input(filename, destination))
    except OSError:
        return None


def c23_compile_job(args):
    filename, stage, destination, converter, compiler, flags, previous, row, append_only = args
    if row is not None:
        cached = copy_c23_cache_row(filename, row, previous, stage, destination)
        if cached is not None:
            return cached, True
        if append_only:
            raise ValueError(f"C23 append-only stale or corrupt cached module: {filename}")
        # A failed staged copy must never stand in for a compiler output.
        (stage / row["c_source"]).unlink(missing_ok=True)
        (stage / row["object"]).unlink(missing_ok=True)
    ir = Path(filename)
    raw = ir.read_bytes()
    ir_hash = hashlib.sha256(raw).hexdigest()
    with llvm.create_context() as context, llvm.parse_assembly(
            raw.decode("utf-8"), context=context) as module:
        module.verify()
        symbols = [fn.name for fn in module.functions if not fn.is_declaration]
    c_source = stage / "c" / (ir.stem + ".c")
    obj = stage / (ir.stem + ".o")
    try:
        subprocess.run([str(converter), str(ir), str(c_source)], check=True)
    except (OSError, subprocess.SubprocessError):
        print("C23 failure stage: translation", file=sys.stderr, flush=True)
        raise
    try:
        # Pass a stable source basename to the COFF writer, independent of
        # the temporary generation path. Keep the output path absolute.
        if sys.platform == "win32":
            subprocess.run([str(compiler), *flags, "-c", c_source.name, "-o", str(obj.resolve())],
                           cwd=c_source.parent, check=True)
        else:
            subprocess.run([str(compiler), *flags, "-c", str(c_source), "-o", str(obj)],
                           check=True)
    except (OSError, subprocess.SubprocessError):
        print("C23 failure stage: compilation", file=sys.stderr, flush=True)
        raise
    if file_digest(ir) != ir_hash:
        raise ValueError(f"IR changed during compilation: {ir}")
    if not obj.stat().st_size:
        raise ValueError(f"empty compiled object: {ir}")
    return ({
        "input": relative_input(ir, destination),
        "object": obj.name,
        "size_bytes": obj.stat().st_size,
        "sha256": file_digest(obj),
        "ir_sha256": ir_hash,
        "c_source": c_source.relative_to(stage).as_posix(),
        "c_sha256": file_digest(c_source),
        "defined_symbols": symbols,
    }, False)


def c23_tool_identity(emit_opt, converter, clang):
    converter = Path(converter).resolve(strict=True)
    compiler = shutil.which(clang)
    if not converter.is_file() or compiler is None:
        raise ValueError("LLVM-to-C converter or Clang executable missing")
    compiler = Path(compiler).resolve(strict=True)
    target = llvm.get_default_triple()
    if not target.startswith("x86_64-"):
        raise ValueError("C23 EE object emission currently requires an x64 host")
    flags = ["-std=c23", f"--target={target}", f"-O{emit_opt}"]
    if sys.platform == "win32":
        if "windows-msvc" not in target:
            raise ValueError("C23 Windows EE objects require the x64 MSVC target")
        # Match the production Windows runtime and avoid conflicting CRT
        # directives when the generated COFF objects are linked with it.
        # Clang defaults to timestamped COFF objects for MSVC incremental
        # linking. Our immutable generations require reproducible objects.
        flags.extend(["-fms-runtime-lib=dll", "-mno-incremental-linker-compatible"])
    else:
        flags.append("-fPIC")
    source_root = Path(__file__).resolve().parents[1] / "r5900"
    identity = {
        "backend": "c23",
        "cache_schema": "ee-c23-generation-v2",
        "runtime_abi_sha256": c23_runtime_abi_digest(source_root),
        "compiler_headers_sha256": c23_header_digest(compiler, flags),
        "target_data_layout": str(get_target_machine(emit_opt, target).target_data),
        "emitter_sha256": file_digest(__file__),
        "compiler_resource_dir": subprocess.check_output(
            [str(compiler), "-print-resource-dir"], text=True).strip(),
        "compiler_environment": {key: os.environ.get(key, "") for key in (
            "CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "INCLUDE",
            "SDKROOT", "PATH", "COMPILER_PATH", "GCC_EXEC_PREFIX",
            "WindowsSdkDir", "WindowsSDKVersion", "VCToolsInstallDir")},
        "optimization_level": emit_opt,
        "target_triple": target,
        "llvm_version": ".".join(map(str, llvm.llvm_version_info)),
        "converter_sha256": file_digest(converter),
        "compiler_sha256": file_digest(compiler),
        "compiler": subprocess.check_output([str(compiler), "--version"], text=True),
        "compiler_flags": flags,
    }
    return converter, compiler, flags, identity


def emit_c23_objects(files, emit_dir, emit_opt, converter, clang,
                     previous=None, append_only=False, jobs=1):
    """Publish a fresh immutable generation, optionally reusing a prior one."""
    if emit_dir.exists() or emit_dir.is_symlink():
        raise ValueError("C23 requires a fresh output directory")
    names = [Path(filename).stem for filename in files]
    if len(set(names)) != len(names):
        raise ValueError("input modules have duplicate basenames")
    converter, compiler, flags, identity = c23_tool_identity(emit_opt, converter, clang)
    source_root = Path(__file__).resolve().parents[1] / "r5900"
    emit_dir = emit_dir.absolute()
    old = {}
    previous_hash = None
    if previous is not None:
        previous = previous.resolve(strict=True)
        old, previous_hash = c23_cache_rows(previous, identity)
        if append_only:
            old_names = {Path(filename).stem for filename in old}
            if any(filename in old or Path(filename).stem in old_names for filename in files):
                raise ValueError("C23 append-only cannot replace an existing module")
            files = sorted([*old, *files])
    emit_dir.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".ee-c23-", dir=emit_dir.parent) as temp:
        stage = Path(temp) / "objects"
        stage.mkdir()
        (stage / "c").mkdir()
        tasks = ((filename, stage, emit_dir, converter, compiler, flags,
                  previous, old.get(filename), append_only) for filename in files)
        workers = min(jobs, len(files))
        # LLVM parsing uses independent process contexts; converter and Clang
        # each run as separate child processes. Ordered map preserves receipts.
        if workers == 1:
            results = list(map(c23_compile_job, tasks))
        else:
            with multiprocessing.get_context("spawn").Pool(
                    processes=workers, maxtasksperchild=64) as pool:
                results = list(pool.imap(c23_compile_job, tasks, chunksize=1))
        entries = [row for row, _ in results]
        reused = sum(hit for _, hit in results)
        if (c23_runtime_abi_digest(source_root) != identity["runtime_abi_sha256"] or
                c23_header_digest(compiler, flags) != identity["compiler_headers_sha256"] or
                file_digest(converter) != identity["converter_sha256"] or
                file_digest(compiler) != identity["compiler_sha256"] or
                any(file_digest(Path(filename)) != row["ir_sha256"]
                    for filename, row in zip(files, entries))):
            raise ValueError("C23 build inputs changed before publication")
        if previous is not None and file_digest(previous / "objects-c23.json") != previous_hash:
            raise ValueError("C23 previous receipt changed during compilation")
        manifest = dict(identity, complete=True, path_format="manifest-relative-v1",
                        workers=workers, reused_objects=reused,
                        previous_manifest_sha256=previous_hash,
                        input_module_count=len(entries), object_count=len(entries),
                        object_bytes=sum(row["size_bytes"] for row in entries),
                        objects=entries)
        # Deliberately separate from objects.json until the cache and linker
        # are backend-aware. A native reader must never accept this inventory.
        (stage / "objects-c23.json").write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        if emit_dir.exists() or emit_dir.is_symlink():
            raise ValueError("C23 destination appeared during compilation")
        stage.rename(emit_dir)
    print(f"EE C23: {len(entries)}/{len(files)} valid; reused={reused}, "
          f"compiled={len(entries) - reused} in {emit_dir}")
    return 0


def main():
    args = sys.argv[1:]
    if not args or "-h" in args or "--help" in args:
        print(__doc__)
        return 0 if args else 2

    emit_opt = None
    emit_dir = None
    incremental = False
    append_only = False
    jobs = 1
    progress_every = 250
    patterns = []
    converter = None
    clang = None
    previous_c23 = None
    for arg in args:
        if arg == "--emit":
            emit_opt = 2
        elif arg.startswith("--emit-opt="):
            emit_opt = int(arg.split("=", 1)[1])
            if not 0 <= emit_opt <= HOST_NATIVE_PROFILE:
                raise SystemExit("--emit-opt must be 0..3 (backend only), 4 (O2 IR + O2 backend), or 5 (host-native O2 backend + selective VU0 FMAC O2 IR)")
        elif arg.startswith("--emit-dir="):
            emit_dir = Path(arg.split("=", 1)[1])
            if emit_opt is None:
                emit_opt = 0
        elif arg.startswith("--llvm-to-c="):
            converter = arg.split("=", 1)[1]
            if not converter:
                raise SystemExit("--llvm-to-c requires a converter executable")
        elif arg.startswith("--clang="):
            clang = arg.split("=", 1)[1]
            if not clang:
                raise SystemExit("--clang requires an executable")
        elif arg.startswith("--reuse-c23="):
            value = arg.split("=", 1)[1]
            if not value:
                raise SystemExit("--reuse-c23 requires a prior inventory directory")
            previous_c23 = Path(value)
        elif arg == "--incremental":
            incremental = True
        elif arg == "--append-only":
            append_only = True
        elif arg.startswith("--jobs="):
            jobs = int(arg.split("=", 1)[1])
            if not 1 <= jobs <= 32:
                raise SystemExit("--jobs must be between 1 and 32")
        elif arg.startswith("--progress="):
            progress_every = max(1, int(arg.split("=", 1)[1]))
        else:
            patterns.append(arg)
    if incremental and emit_dir is None:
        raise SystemExit("--incremental requires --emit-dir")
    if append_only and (not incremental or emit_dir is None):
        raise SystemExit("--append-only requires --incremental and --emit-dir")

    files = sorted({str(Path(name).resolve()) for pattern in patterns for name in glob.glob(pattern)})
    if not files:
        print("No LLVM IR files matched the supplied pattern(s).")
        return 2

    if converter is not None:
        if (emit_dir is None or emit_opt not in range(4) or
                not clang or incremental != (previous_c23 is not None)):
            raise SystemExit("C23 requires fresh --emit-dir, explicit --clang, "
                             "O0..O3; --incremental requires --reuse-c23")
        try:
            return emit_c23_objects(files, emit_dir, emit_opt, converter, clang,
                                    previous_c23, append_only, jobs)
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
            print(f"verify_ir: C23 emission failed: {exc}", file=sys.stderr)
            return 1
    if clang is not None or previous_c23 is not None:
        raise SystemExit("--clang and --reuse-c23 require --llvm-to-c")
    if emit_dir is not None and (emit_dir / "objects-c23.json").exists():
        raise SystemExit("native emission refuses a C23 object inventory")
    target_triple = llvm.get_default_triple() if emit_opt is not None else None
    if emit_opt == HOST_NATIVE_PROFILE:
        try:
            identity = native_target_identity(emit_opt)
            get_target_machine(emit_opt, target_triple)
            print(f"verify_ir: host-native O2 CPU={identity['cpu']} "
                  f"features={identity['features']}", flush=True)
        except Exception as exc:
            print(f"verify_ir: host-native target setup failed: {exc}", file=sys.stderr)
            return 1
    if emit_opt in (IR_PIPELINE_PROFILE, HOST_NATIVE_PROFILE):
        try:
            preflight_ir_pipeline(target_triple, emit_opt)
        except Exception as exc:
            print(f"verify_ir: O2 IR pipeline preflight failed (LLVM "
                  f"{llvm.llvm_version_info}): {exc}", file=sys.stderr)
            return 1
    if emit_dir is not None:
        emit_dir.mkdir(parents=True, exist_ok=True)
        object_names = [Path(filename).stem + ".o" for filename in files]
        if len(set(object_names)) != len(object_names):
            raise SystemExit("input modules have duplicate basenames; refusing to overwrite objects")

    start = time.monotonic()
    try:
        reused = (append_cached_objects(
            emit_dir, emit_opt, target_triple, files
        ) if append_only else (
            cached_objects(emit_dir, emit_opt, target_triple, files)
            if incremental else {}))
    except (OSError, ValueError, KeyError, TypeError) as exc:
        print(f"verify_ir: append-only refused: {exc}", file=sys.stderr)
        return 1
    reuse_seconds = time.monotonic() - start
    pending = (files if append_only else
               [filename for filename in files if filename not in reused])
    total_count = len(reused) + len(pending)
    if emit_dir is not None:
        if append_only:
            print(
                f"verify_ir: append-only preserved {len(reused)} cached object(s) "
                f"without rehash; emitting {len(pending)} new module(s)",
                flush=True,
            )
        else:
            print(
                f"verify_ir: reused {len(reused)}/{len(files)} cached object(s); "
                f"emitting {len(pending)} with "
                f"{min(jobs, max(1, len(pending)), max(1, len(pending) // 6))} worker(s)",
                flush=True,
            )

    emitted = dict(reused)
    ok = len(reused)
    bad = 0
    object_bytes = sum(item["size_bytes"] for item in reused.values())
    errors = collections.Counter()
    first = {}
    slowest = (0.0, "")
    worker_seconds = 0.0
    worker_stages = collections.Counter()
    slowest_modules = []

    def record(result):
        nonlocal ok, bad, object_bytes, slowest, worker_seconds
        worker_seconds += result["elapsed"]
        worker_stages.update(result.get("worker_stages", {}))
        sample = (result["elapsed"], result["filename"])
        if len(slowest_modules) < 10:
            heapq.heappush(slowest_modules, sample)
        elif sample > slowest_modules[0]:
            heapq.heapreplace(slowest_modules, sample)
        if result["valid"]:
            ok += 1
            object_bytes += result["object_size"]
            if result["entry"] is not None:
                emitted[result["filename"]] = result["entry"]
        else:
            bad += 1
            lines = result["error"].strip().splitlines() or ["unknown error"]
            error_lines = [line for line in lines if "error:" in line]
            key = re.sub(
                r"\d+", "N",
                re.sub(r"%\w+", "%X", (error_lines[0] if error_lines else lines[0])),
            )[:110]
            errors[key] += 1
            first.setdefault(key, result["filename"])
        if result["elapsed"] > slowest[0]:
            slowest = (result["elapsed"], result["filename"])
        complete = ok + bad
        if complete % progress_every == 0 or complete == total_count:
            mode = f", object bytes {object_bytes:,}" if emit_opt is not None else ""
            print(
                f"[{complete}/{total_count}] valid={ok} invalid={bad}{mode} "
                f"elapsed={time.monotonic() - start:.1f}s", flush=True,
            )

    # Each Windows worker is a spawned interpreter that re-imports llvmlite
    # (~0.2 s). A live cache-miss batch has only a few dozen modules; one
    # worker per ~6 modules measured fastest (25 modules: 1.51 s with one
    # worker, 0.87 s with four, 1.14 s with sixteen).
    workers = min(jobs, len(pending), max(1, len(pending) // 6))
    compile_started = time.monotonic()
    if emit_opt in (IR_PIPELINE_PROFILE, HOST_NATIVE_PROFILE) and (
            workers > 1 or len(pending) > IR_PIPELINE_WORKER_MODULES):
        # Pool.maxtasksperchild reclaims native allocations even when
        # LLVM or the process allocator retains them after context teardown.
        # Spawn rather than fork a process that has initialized LLVM in
        # preflight. One input per task keeps the recycle limit meaningful.
        print(f"verify_ir: recycling IR pipeline workers every "
              f"{IR_PIPELINE_WORKER_MODULES} modules", flush=True)
        tasks = ((name, emit_opt, emit_dir, target_triple) for name in pending)
        with multiprocessing.get_context("spawn").Pool(
                processes=workers, maxtasksperchild=IR_PIPELINE_WORKER_MODULES) as pool:
            for result in pool.imap_unordered(compile_module_job, tasks, chunksize=1):
                record(result)
    elif workers > 1:
        with ProcessPoolExecutor(max_workers=workers) as executor:
            futures = [
                executor.submit(compile_module, filename, emit_opt, emit_dir, target_triple)
                for filename in pending
            ]
            for future in as_completed(futures):
                record(future.result())
    else:
        for filename in pending:
            record(compile_module(filename, emit_opt, emit_dir, target_triple))

    compilation_wall = time.monotonic() - compile_started
    manifest_started = time.monotonic()
    if not pending:
        record_progress = f"[{ok}/{total_count}] valid={ok} invalid={bad} elapsed={time.monotonic() - start:.1f}s"
        print(record_progress, flush=True)

    if emit_dir is not None and (not append_only or bad == 0):
        manifest_order = sorted(emitted) if append_only else files
        manifest = {
            "path_format": "manifest-relative-v1",
            "complete": bad == 0 and len(emitted) == len(manifest_order),
            "llvm_version": ".".join(map(str, llvm.llvm_version_info)),
            "target_triple": target_triple,
            "optimization_level": emit_opt,
            "ir_pipeline": ir_pipeline_id(emit_opt),
            "native_target": native_target_identity(emit_opt),
            "backend_optimization_level": backend_opt(emit_opt),
            "input_module_count": len(manifest_order),
            "object_count": len(emitted),
            "object_bytes": sum(item["size_bytes"] for item in emitted.values()),
            "objects": [dict(emitted[name], input=relative_input(name, emit_dir))
                        for name in manifest_order if name in emitted],
        }
        write_atomic(
            emit_dir / "objects.json",
            (json.dumps(manifest, indent=2) + "\n").encode("utf-8"),
        )

    metrics.emit_child({
        "tool": "verify_ir", "profile": emit_opt, "workers": workers,
        "total_modules": total_count, "cache_hits": len(reused),
        "cache_misses": len(pending), "valid_modules": ok, "invalid_modules": bad,
        "object_bytes": object_bytes, "worker_seconds": worker_seconds,
        "throughput_modules_per_second": len(pending) / compilation_wall if compilation_wall else 0.0,
        "slowest_module": {"path": slowest[1], "seconds": slowest[0]},
        "slowest_modules": [{"path": path, "seconds": elapsed}
                            for elapsed, path in sorted(slowest_modules, reverse=True)],
        "worker_stages": dict(worker_stages),
        "stages": {"native_object_reuse": reuse_seconds,
                   "native_compile_wall": compilation_wall,
                   "object_manifest_serialization": time.monotonic() - manifest_started},
    })
    print(
        f"LLVM {llvm.llvm_version_info}: {ok}/{total_count} valid, {bad} invalid"
        + (f", {object_bytes / 1e6:.2f} MB object code (opt={emit_opt})"
           if emit_opt is not None else "")
        + (" written to " + str(emit_dir) if emit_dir is not None else "")
        + f" ({time.monotonic() - start:.1f}s; reused={len(reused)})"
    )
    if slowest[0]:
        print(f"slowest module: {slowest[0]:.2f}s {slowest[1]}")
    if emitted:
        # Rank the complete validated inventory, including cache hits.
        # Object file bytes include metadata/relocations, not just .text.
        print("Largest native objects (file bytes):", flush=True)
        ranked = sorted(emitted.values(),
                        key=lambda item: (-item["size_bytes"], item["object"]))
        for item in ranked[:10]:
            share = 100.0 * item["size_bytes"] / object_bytes if object_bytes else 0.0
            print(f"  {item['size_bytes']:12,}  {share:6.2f}%  {item['object']}")
    for key, count in errors.most_common(8):
        print(f"  {count:5d}x {key}\n         e.g. {first[key]}")
    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(main())
