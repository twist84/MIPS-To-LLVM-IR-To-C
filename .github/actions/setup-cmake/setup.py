"""Install one exact Kitware release, with no release API lookup."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

VERSION = "4.5.1"
ASSETS = {
    "linux": ("linux-x86_64", ".tar.gz",
              "83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d"),
    "win32": ("windows-x86_64", ".zip",
              "bfe6eadb245dc8213e0d3feea316b520cb2aae92f5667ffd76059ba6b05c430c"),
}


def validate(root):
    if not (root / "share/cmake-4.5/Modules/CMakeDetermineSystem.cmake").is_file():
        return False
    for name in ("cmake", "ctest", "cpack"):
        executable = root / "bin" / (name + (".exe" if sys.platform == "win32" else ""))
        try:
            result = subprocess.run([str(executable), "--version"], check=True,
                                    capture_output=True, text=True, timeout=15)
            if result.stdout.splitlines()[0].strip() != f"{name} version {VERSION}":
                return False
        except (OSError, IndexError, subprocess.SubprocessError):
            return False
    return True


def download(asset, expected, target):
    urls = (
        f"https://github.com/Kitware/CMake/releases/download/v{VERSION}/{asset}",
        f"https://cmake.org/files/v4.5/{asset}",
    )
    for url in urls:
        try:
            subprocess.run(["curl.exe" if sys.platform == "win32" else "curl",
                            "--fail", "--location", "--retry", "3", "--retry-all-errors",
                            "--connect-timeout", "20", "--max-time", "180", "--retry-max-time", "300",
                            "--output", str(target), url], check=True)
            digest = hashlib.sha256()
            with target.open("rb") as stream:
                for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(chunk)
            actual = digest.hexdigest()
            if actual != expected:
                raise ValueError(f"SHA-256 mismatch for {url}: {actual}")
            return
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            print(f"Download failed: {error}", file=sys.stderr, flush=True)
            target.unlink(missing_ok=True)
    raise RuntimeError("Both pinned CMake release download locations failed")


def main():
    if os.environ.get("RUNNER_ARCH") != "X64" or sys.platform not in ASSETS:
        raise RuntimeError("Pinned CI CMake installer supports Linux and Windows x64")
    platform, extension, expected = ASSETS[sys.platform]
    name = f"cmake-{VERSION}-{platform}"
    # Preserve the existing actions/tool-cache layout and cache key so
    # already restored installations can be used without any network access.
    cache = Path(os.environ["RUNNER_TOOL_CACHE"]) / "cmake" / VERSION / "x64"
    root = cache / name
    if sys.argv[1:] == ["--verify-active"]:
        for tool in ("cmake", "ctest", "cpack"):
            active = shutil.which(tool)
            expected_tool = root / "bin" / (tool + (".exe" if sys.platform == "win32" else ""))
            if not active or Path(active).resolve() != expected_tool.resolve():
                raise RuntimeError(f"{tool} resolves to {active}, expected {expected_tool}")
            result = subprocess.check_output([active, "--version"], text=True, timeout=15)
            version = result.splitlines()[0].strip()
            if version != f"{tool} version {VERSION}":
                raise RuntimeError(f"Unexpected active tool version: {version}")
            print(f"{version}: {active}", flush=True)
        return
    if sys.argv[1:]:
        raise RuntimeError(f"Unknown CMake setup arguments: {sys.argv[1:]}")
    if validate(root):
        print(f"Using installed CMake {VERSION} (no download or release lookup): {root}", flush=True)
    else:
        if root.exists():
            print("Cached CMake failed validation; repairing installation.", flush=True)
        cache.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="cmake-install-", dir=cache.parent) as directory:
            staging = Path(directory)
            archive = staging / (name + extension)
            download(archive.name, expected, archive)
            if extension == ".zip":
                with zipfile.ZipFile(archive) as source:
                    source.extractall(staging)
            else:
                subprocess.run(["tar", "-xzf", str(archive), "-C", str(staging)], check=True)
            extracted = staging / name
            if not validate(extracted):
                raise RuntimeError("Downloaded CMake failed installation validation")
            cache.mkdir(parents=True, exist_ok=True)
            if root.exists():
                shutil.rmtree(root)
            extracted.rename(root)
            cache.with_suffix(".complete").touch()
        print(f"Installed and verified CMake {VERSION}: {root}", flush=True)
    with open(os.environ["GITHUB_PATH"], "a", encoding="utf-8") as stream:
        stream.write(str(root / "bin") + "\n")


if __name__ == "__main__":
    main()
