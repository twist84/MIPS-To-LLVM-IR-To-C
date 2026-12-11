"""Exact-key R5900 headless fixture executable cache for hosted backend CI."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build-ps2-backend-recomp"
SUFFIX = ".exe" if sys.platform == "win32" else ""
BINARIES = tuple(BUILD / "r5900" / (name + SUFFIX) for name in ("ee_recomp", "ee_game_runner", "iop_recomp", "vu1_recomp", "ee_vu1_aot_fixture"))
RECEIPT = BUILD / "fixture-cache.json"
CONFIG = ("-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DMIPS_BUILD_R5900=ON",
          "-DMIPS_BUILD_R3000A=OFF", "-DBUILD_TESTING=ON",
          "-DMIPS_BUILD_PS2_BACKEND=OFF", "-DMIPS_BUILD_PS2_BACKEND_LLVM=OFF",
          "-DMIPS_BUILD_EE_ORC=OFF", "-DMIPS_BUILD_LLVM_TO_C=OFF",
          "-DMIPS_BUILD_RAYLIB_LAUNCHER=OFF", "-DEE_ENABLE_WEBGPU=OFF",
          "-DEE_ENABLE_RAYLIB_WINDOW=OFF")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


def tool(name):
    path = shutil.which(name)
    if not path:
        raise ValueError(f"Missing fixture tool: {name}")
    return Path(path).absolute()


def identity():
    windows = sys.platform == "win32"
    names = ("cl.exe", "link.exe", "lib.exe") if windows else ("cc", "c++", "ld", "ar")
    tools = {name: digest(tool(name)) for name in (*names, "cmake", "ninja")}
    image = {name: os.environ.get(name, "") for name in ("ImageOS", "ImageVersion", "RUNNER_ARCH", "RUNNER_OS")}
    if not image["ImageOS"] or not image["ImageVersion"]:
        raise ValueError("Hosted runner image identity required for fixture cache")
    r5900 = git("-C", "r5900", "rev-parse", "HEAD")
    if r5900 != git("rev-parse", "HEAD:r5900"):
        raise ValueError("R5900 checkout differs from pinned submodule")
    # Source trees include all parent common headers and CMake helpers.
    # Pinned R5900 includes the headless audio dependency revision.
    sources = {name: git("rev-parse", "HEAD:" + name) for name in
               ("CMakeLists.txt", "common", "tests_r5900", ".github/actions/setup-msvc",
                ".github/actions/setup-cmake", ".github/workflows/native-ps2-backend.yml",
                "tools_r5900/ci/backend_fixture_cache.py")}
    environment = {name: os.environ.get(name, "") for name in
                   ("CC", "CXX", "CFLAGS", "CXXFLAGS", "LDFLAGS", "CL", "_CL_", "LINK",
                    "CMAKE_GENERATOR", "CMAKE_TOOLCHAIN_FILE", "VCToolsVersion", "WindowsSDKVersion")}
    return {"schema": "ps2-ci-fixture-cache-v1", "r5900": r5900,
            "image": image, "tools": tools, "sources": sources,
            "config": list(CONFIG), "environment": environment}


def key(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode("utf-8")).hexdigest()


def build():
    cc = tool("cl.exe" if sys.platform == "win32" else "cc")
    cxx = tool("cl.exe" if sys.platform == "win32" else "c++")
    subprocess.run(["cmake", "-S", str(ROOT), "-B", str(BUILD), *CONFIG,
                    f"-DCMAKE_C_COMPILER={cc}", f"-DCMAKE_CXX_COMPILER={cxx}"],
                   cwd=ROOT, check=True)
    subprocess.run(["cmake", "--build", str(BUILD), "--parallel",
                    str(min(4, os.cpu_count() or 2)), "--target", "ee_recomp", "ee_game_runner", "iop_recomp",
                    "vu1_recomp", "ee_vu1_aot_fixture", "--", "-k", "0"],
                   cwd=ROOT, check=True)


def file_inventory():
    result = {}
    for path in BINARIES:
        if path.is_symlink() or not path.is_file() or path.stat().st_size == 0:
            raise ValueError(f"Missing or invalid fixture executable: {path}")
        result[path.name] = {"sha256": digest(path), "size": path.stat().st_size}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("key", "build", "verify"))
    args = parser.parse_args()
    current = identity()
    cache_key = key(current)
    if args.command == "key":
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as stream:
            stream.write(f"key={cache_key}\n")
        print(f"R5900 fixture cache key: {cache_key}", flush=True)
    elif args.command == "build":
        build()
        if identity() != current:
            raise ValueError("Fixture build inputs changed")
        receipt = {"identity": current, "key": cache_key, "files": file_inventory()}
        RECEIPT.write_text(json.dumps(receipt, sort_keys=True, indent=2) + "\n", encoding="utf-8")
    else:
        if RECEIPT.is_symlink() or not RECEIPT.is_file():
            raise ValueError("Missing R5900 fixture cache receipt")
        receipt = json.loads(RECEIPT.read_text(encoding="utf-8"))
        if receipt != {"identity": current, "key": cache_key, "files": file_inventory()}:
            raise ValueError("R5900 fixture cache identity or executable digest mismatch")
        print(f"Verified R5900 fixture executables: {cache_key}", flush=True)


if __name__ == "__main__":
    main()
