#!/usr/bin/env python3
"""Build an isolated x64 C23 IOP/VU1 runtime bundle from explicit captures."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import run_game
import shared_ee_ir as shared_ir
import verify_ir
from r5900_layout import game_identity, resolve_host_path

ROOT = Path(__file__).resolve().parents[1]
SCHEMA = "r5900-c23-aot-bundle-v1"
EXE_SUFFIX = ".exe" if sys.platform == "win32" else ""
LIB_SUFFIX = ".dll" if sys.platform == "win32" else ".so"
RUNNER_NAME = "ee_game_runner" + EXE_SUFFIX


def inventory(directory):
    result = {}
    for path in sorted(directory.rglob("*")):
        if path.is_symlink():
            raise ValueError(f"symlink in bundle inventory: {path}")
        if path.is_file():
            result[path.relative_to(directory).as_posix()] = verify_ir.file_digest(path)
    return result


def identity(elf, converter, clang, iop_build, vu1_build, opt):
    key, elf_id = game_identity(elf)
    _, _, _, compiler = verify_ir.c23_tool_identity(opt, converter, clang)
    return {
        "schema": SCHEMA, "backend": "c23", "elf_key": key, "elf_identity": elf_id,
        "compiler": compiler, "runtime_sources": run_game.translation_inputs(
            elf, run_game.native_executable(vu1_build, "ee_recomp"), run_game.SOURCE_DIR),
        "iop_recomp_sha256": verify_ir.file_digest(run_game.native_executable(iop_build, "iop_recomp")),
        "vu1_recomp_sha256": verify_ir.file_digest(run_game.native_executable(vu1_build, "vu1_recomp")),
        "builders": {name: verify_ir.file_digest(ROOT / "tools_r5900" / name)
                     for name in ("prepare_c23_aot.py", "build_iop_aot.py", "build_vu1_aot.py")},
    }


def run(command):
    subprocess.run([str(arg) for arg in command], check=True)


def verify_bundle(bundle, elf, converter, clang, recomp):
    bundle = bundle.resolve(strict=True)
    receipt = shared_ir.read_json(bundle / "bundle.json")
    saved = receipt["identity"]
    key, elf_id = game_identity(elf)
    if (saved.get("schema") != SCHEMA or saved.get("backend") != "c23" or
            saved.get("elf_key") != key or saved.get("elf_identity") != elf_id):
        raise ValueError("C23 AOT bundle ELF/backend mismatch")
    _, _, _, current = verify_ir.c23_tool_identity(
        saved["compiler"]["optimization_level"], converter, clang)
    if current != saved["compiler"]:
        raise ValueError("C23 AOT bundle compiler or ABI mismatch")
    if saved["runtime_sources"] != run_game.translation_inputs(elf, recomp, run_game.SOURCE_DIR):
        raise ValueError("C23 AOT bundle runtime source identity mismatch")
    for name, digest in saved["builders"].items():
        if verify_ir.file_digest(ROOT / "tools_r5900" / name) != digest:
            raise ValueError("C23 AOT bundle builder changed")
    actual = inventory(bundle)
    actual.pop("bundle.json")
    if actual != receipt["files"]:
        raise ValueError("C23 AOT bundle artifact inventory mismatch")
    vu = shared_ir.read_json(bundle / "vu1" / "vu1-static-receipt.json")
    if vu.get("backend") != "c23" or not vu.get("programs"):
        raise ValueError("C23 VU1 receipt missing or incompatible")
    if not list((bundle / "iop" / "modules").glob("*" + LIB_SUFFIX)):
        raise ValueError("C23 IOP inventory empty")
    runner = bundle / RUNNER_NAME
    if not runner.is_file() or not os.access(runner, os.X_OK):
        raise ValueError("C23 AOT runner missing")
    return runner, bundle / "iop" / "modules"


def prepare(elf, converter, clang, iop_build, vu1_build, iop_capture,
            vu1_capture, output, opt, jobs):
    if sys.platform not in ("linux", "win32"):
        raise ValueError("C23 AOT bundle requires Linux or Windows x64")
    output = output.absolute()
    if output.exists() or output.is_symlink():
        raise ValueError("C23 AOT bundle requires a fresh output")
    output = resolve_host_path(output)
    for protected in (iop_capture, vu1_capture, iop_build, vu1_build):
        if output.resolve().is_relative_to(protected) or protected.is_relative_to(output.resolve()):
            raise ValueError("C23 AOT bundle output must be separate from captures and builds")
    initial = identity(elf, converter, clang, iop_build, vu1_build, opt)
    captures = {"iop": inventory(iop_capture), "vu1": inventory(vu1_capture)}
    if not all(captures.values()):
        raise ValueError("C23 AOT bundle requires both capture inventories")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".c23-aot-", dir=output.parent) as temp:
        stage = Path(temp) / "bundle"
        stage.mkdir()
        common = ["--llvm-to-c", converter, "--clang", clang, "--opt", opt, "--jobs", jobs]
        run([sys.executable, ROOT / "tools_r5900" / "build_iop_aot.py",
             "--build-dir", iop_build, "--capture", iop_capture,
             "--out", stage / "iop", *common])
        run([sys.executable, ROOT / "tools_r5900" / "build_vu1_aot.py",
             "--build-dir", vu1_build, "--capture", vu1_capture,
             "--out", stage / "vu1", "--static-only", *common])
        build = Path(temp) / "runner-build"
        host_flags = []
        if sys.platform == "win32":
            # Match the already validated Windows EE and VU1 COFF ABI/CRT.
            cxx = run_game.c23_link_compiler(clang)
            host_flags = [f"-DCMAKE_C_COMPILER={shutil.which(clang)}",
                          f"-DCMAKE_CXX_COMPILER={cxx}",
                          "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL"]
        run(["cmake", "-S", ROOT, "-B", build, "-G", "Ninja", *host_flags,
             "-DCMAKE_BUILD_TYPE=Release", "-DMIPS_BUILD_R5900=ON",
             "-DMIPS_BUILD_R3000A=OFF", "-DMIPS_BUILD_LLVM_TO_C=OFF",
             "-DEE_ENABLE_WEBGPU=OFF", "-DEE_ENABLE_RAYLIB_WINDOW=OFF",
             f"-DEE_VU1_AOT_STATIC_MANIFEST={stage / 'vu1' / 'vu1-objects.cmake'}"])
        run(["cmake", "--build", build, "--parallel", jobs, "--target", "ee_game_runner"])
        shutil.copy2(build / "r5900" / RUNNER_NAME, stage / RUNNER_NAME)
        if (identity(elf, converter, clang, iop_build, vu1_build, opt) != initial or
                captures != {"iop": inventory(iop_capture), "vu1": inventory(vu1_capture)}):
            raise ValueError("C23 AOT bundle inputs changed during compilation")
        shared_ir.write_json(stage / "bundle.json",
                             {"identity": initial, "captures": captures, "files": inventory(stage)})
        verify_bundle(stage, elf, converter, clang,
                      run_game.native_executable(vu1_build, "ee_recomp"))
        if output.exists() or output.is_symlink():
            raise ValueError("C23 AOT bundle destination appeared during build")
        stage.rename(output)
    print(f"C23 AOT runtime bundle: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--llvm-to-c", required=True, type=Path)
    parser.add_argument("--clang", required=True)
    for name in ("iop-build", "vu1-build", "iop-capture", "vu1-capture", "out"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--opt", choices=range(4), type=int, default=2)
    parser.add_argument("--jobs", choices=range(1, 33), type=int, default=8)
    args = parser.parse_args()
    try:
        prepare(resolve_host_path(args.elf, strict=True),
                resolve_host_path(args.llvm_to_c, strict=True), args.clang,
                resolve_host_path(args.iop_build, strict=True),
                resolve_host_path(args.vu1_build, strict=True),
                resolve_host_path(args.iop_capture, strict=True),
                resolve_host_path(args.vu1_capture, strict=True),
                args.out, args.opt, args.jobs)
    except (OSError, ValueError, RuntimeError, KeyError, TypeError, subprocess.SubprocessError) as exc:
        print(f"C23 AOT bundle refused: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
