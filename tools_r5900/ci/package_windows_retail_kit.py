"""Package authenticated Windows foundation tools and smoke-test without SDK."""
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

from windows_foundation_inputs import ARCHIVE, RECEIPT, ROOT, revision

TOOLS = {
    "build-llvm-to-c-windows/llvm_to_c/llvm_to_c.exe": "bin/llvm_to_c.exe",
    "build-ee-windows/r5900/ee_recomp.exe": "bin/ee_recomp.exe",
    "build-ee-windows/r5900/ee_game_runner.exe": "bin/ee_game_runner.exe",
}
MANIFEST = "kit-manifest.json"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def git(*args, cwd=ROOT):
    return subprocess.check_output(["git", *args], cwd=cwd)


def pack(destination, wheelhouse):
    parent = revision()
    submodule = git("rev-parse", "HEAD:r5900").decode().strip()
    if git("rev-parse", "HEAD", cwd=ROOT / "r5900").decode().strip() != submodule:
        raise ValueError("R5900 source revision mismatch")
    with zipfile.ZipFile(ARCHIVE) as original:
        receipt = json.loads(original.read(RECEIPT))
        if receipt["revision"] != parent:
            raise ValueError("foundation tool revision mismatch")
        files = {}
        for source, target in TOOLS.items():
            data = (ROOT / source).read_bytes()
            if digest(data) != receipt["sha256"][source]:
                raise ValueError(f"foundation tool hash mismatch: {source}")
            files[target] = data
    for cwd, prefix, paths in (
            (ROOT, "", ("common", "tools_r5900", "tests_llvm_to_c", "tests_r5900",
                        "llvm_to_c", "CMakeLists.txt", "README.md")),
            (ROOT / "r5900", "r5900/", ())):
        archive = git("archive", "--format=zip", "HEAD", *paths, cwd=cwd)
        with zipfile.ZipFile(io.BytesIO(archive)) as source:
            for member in source.infolist():
                if not member.is_dir():
                    name = prefix + member.filename
                    if name in files:
                        raise ValueError(f"duplicate kit source: {name}")
                    files[name] = source.read(member)
    files["run_retail_kit.py"] = files["tools_r5900/ci/run_windows_retail_kit.py"]
    wheels = list(wheelhouse.glob("llvmlite-0.50.0-cp312-*-win_amd64.whl"))
    if len(wheels) != 1:
        raise ValueError("exactly one pinned Windows wheel required")
    files["wheelhouse/" + wheels[0].name] = wheels[0].read_bytes()
    receipt = {"schema": "windows-retail-kit-v1", "platform": "windows-x64",
               "parent": parent, "r5900": submodule,
               "files": {name: digest(data) for name, data in sorted(files.items())}}
    with zipfile.ZipFile(destination, "x", zipfile.ZIP_DEFLATED, compresslevel=3) as output:
        for name, data in sorted(files.items()):
            output.writestr(name, data)
        output.writestr(MANIFEST, json.dumps(receipt, indent=2) + "\n")


def smoke(archive, sdk):
    with tempfile.TemporaryDirectory(prefix="retail-smoke-", dir=os.environ["RUNNER_TEMP"]) as temp:
        work = Path(temp)
        kit = work / "kit"
        with zipfile.ZipFile(archive) as source:
            source.extractall(kit)
        # Copy only executable compiler drivers, their runtime DLLs and
        # Clang resource headers/runtime. No LLVM dev headers/libs/CMake.
        compiler = work / "compiler"
        (compiler / "bin").mkdir(parents=True)
        for name in ("clang.exe", "clang++.exe", "lld-link.exe"):
            shutil.copy2(sdk / "bin" / name, compiler / "bin" / name)
        for path in (sdk / "bin").glob("*.dll"):
            shutil.copy2(path, compiler / "bin" / path.name)
        shutil.copytree(sdk / "lib/clang", compiler / "lib/clang")
        for relative in ("include/llvm", "lib/LLVMCore.lib", "lib/cmake/llvm"):
            assert not (compiler / relative).exists(), relative
        env = dict(os.environ)
        for key in ("FOUNDATION_LLVM_SDK", "LLVM_DIR", "LLVM_INSTALL_DIR", "CMAKE_PREFIX_PATH"):
            env.pop(key, None)
        env["PATH"] = os.pathsep.join([str(compiler / "bin"), *(
            value for value in env["PATH"].split(os.pathsep)
            if not Path(value).resolve().is_relative_to(sdk))])
        env["PYTHONDONTWRITEBYTECODE"] = "1"
        # Hide the restored SDK itself for the entire smoke test; restore
        # it afterwards so CI cache lifecycle is unaffected.
        hidden = sdk.with_name(sdk.name + "-hidden-for-retail-smoke")
        if hidden.exists():
            raise ValueError("SDK hide destination already exists")
        sdk.rename(hidden)
        try:
            assert not sdk.exists()
            command = [sys.executable, str(kit / "run_retail_kit.py"),
                       "--clang", str(compiler / "bin/clang.exe"), "--self-test"]
            subprocess.run(command, cwd=work, env=env, check=True, timeout=600)
            victim = kit / "bin/ee_recomp.exe"
            with victim.open("ab") as stream:
                stream.write(b"tamper")
            result = subprocess.run(command, cwd=work, env=env, capture_output=True, text=True)
            assert result.returncode == 1 and "artifact inventory mismatch" in result.stderr
            print("Windows SDK-free extracted kit and tamper refusal: PASS", flush=True)
        finally:
            hidden.rename(sdk)


if __name__ == "__main__":
    temp = Path(os.environ["RUNNER_TEMP"])
    destination = temp / "retail-kit-windows-x64.zip"
    pack(destination, temp / "foundation-wheels-win")
    smoke(destination, Path(os.environ["FOUNDATION_LLVM_SDK"]).resolve(strict=True))
