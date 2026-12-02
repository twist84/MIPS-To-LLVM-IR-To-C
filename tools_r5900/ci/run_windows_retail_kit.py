#!/usr/bin/env python3
"""Run an extracted, revision-pinned Windows x64 EE comparison kit."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import venv

ROOT = Path(__file__).resolve().parent
RECEIPT = "kit-manifest.json"
CONVERTER = ROOT / "bin/llvm_to_c.exe"
BUILD = ROOT / "bin"


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def inventory(root):
    files = {}
    for path in sorted(root.rglob("*")):
        if path.is_symlink() or path.is_junction():
            raise ValueError(f"unexpected link in kit: {path}")
        if path.is_file() and path != root / RECEIPT:
            files[path.relative_to(root).as_posix()] = digest(path)
    return files


def verify():
    receipt = json.loads((ROOT / RECEIPT).read_text(encoding="utf-8"))
    if (receipt["schema"] != "windows-retail-kit-v1" or
            receipt["platform"] != "windows-x64" or
            not all(re.fullmatch(r"[0-9a-f]{40}", receipt[key])
                    for key in ("parent", "r5900")) or
            inventory(ROOT) != receipt["files"]):
        raise ValueError("retail kit revision or artifact inventory mismatch")
    return receipt


def compiler_environment(clang):
    if sys.platform != "win32" or struct.calcsize("P") != 8 or sys.version_info[:2] != (3, 12):
        raise ValueError("kit requires Windows x64 Python 3.12")
    found = shutil.which(clang)
    if not found:
        raise ValueError("Clang 22 executable not found")
    compiler = Path(found).resolve(strict=True)
    cxx = compiler.with_name("clang++.exe")
    lld = compiler.with_name("lld-link.exe")
    if not cxx.is_file() or not lld.is_file():
        raise ValueError("matching clang++.exe and lld-link.exe required")
    version = subprocess.check_output([str(compiler), "--version"], text=True)
    if not re.search(r"clang version 22\.", version):
        raise ValueError("Clang 22.x required")
    if not os.environ.get("INCLUDE") or not os.environ.get("LIB"):
        raise ValueError("activate an x64 Visual Studio Developer Command Prompt first")
    env = dict(os.environ)
    env.update(CXX=str(cxx), PATH=str(compiler.parent) + os.pathsep + env["PATH"],
               PYTHONDONTWRITEBYTECODE="1", PIP_NO_INDEX="1")
    print(version, flush=True)
    return compiler, env


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("elf", nargs="?", type=Path)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--clang", default="clang.exe")
    for name in ("disc", "out", "memcard", "recording", "iop-aot", "vu1-aot"):
        parser.add_argument("--" + name, type=Path)
    for name, default in (("max-dispatches", 10000), ("trace-every", 1),
                          ("rtc", 1167609600), ("timeout", 600),
                          ("compile-timeout", 3600), ("opt", 2), ("jobs", 2)):
        parser.add_argument("--" + name, type=int, default=default)
    args = parser.parse_args()
    try:
        receipt = verify()
        print(f"Retail kit: parent={receipt['parent']} r5900={receipt['r5900']}", flush=True)
        if args.self_test:
            if any((args.elf, args.disc, args.out, args.memcard, args.recording,
                    args.iop_aot, args.vu1_aot)):
                raise ValueError("self-test does not accept retail inputs")
        else:
            if not all((args.elf, args.disc, args.out)):
                raise ValueError("retail replay requires ELF, --disc and --out")
            out = args.out.resolve()
            if out == ROOT or ROOT in out.parents or out in ROOT.parents:
                raise ValueError("output must not overlap the extracted kit")
        compiler, env = compiler_environment(args.clang)
        with tempfile.TemporaryDirectory(prefix="windows-retail-kit-") as temporary:
            work = Path(temporary)
            # Verify inputs before creating a temporary venv; never install
            # packages into or write bytecode inside the authenticated kit.
            venv.EnvBuilder(with_pip=True).create(work / "venv")
            python = work / "venv/Scripts/python.exe"
            subprocess.run([str(python), "-m", "pip", "install", "--no-index",
                            "--find-links", str(ROOT / "wheelhouse"),
                            "llvmlite==0.50.0"], env=env, check=True)
            if args.self_test:
                command = [python, ROOT / "tests_llvm_to_c/test_fixed_replay.py",
                           BUILD, CONVERTER, compiler]
            else:
                command = [python, ROOT / "tools_r5900/compare_ee_c23_replay.py",
                           args.elf, "--runner", BUILD / "ee_game_runner.exe",
                           "--ee-recomp", BUILD / "ee_recomp.exe",
                           "--llvm-to-c", CONVERTER, "--clang", compiler,
                           "--disc", args.disc, "--out", args.out]
                for name in ("memcard", "recording", "iop_aot", "vu1_aot",
                             "max_dispatches", "trace_every", "rtc", "timeout",
                             "compile_timeout", "opt", "jobs"):
                    value = getattr(args, name)
                    if value is not None:
                        command += ["--" + name.replace("_", "-"), value]
            result = subprocess.run([str(arg) for arg in command], env=env,
                                    cwd=Path.cwd(), check=False)
        if verify() != receipt:
            raise ValueError("retail kit changed during replay")
        return result.returncode
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        print(f"Windows retail kit refused: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
