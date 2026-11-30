"""Gate all original Windows ps2autotests using already validated EE tools."""
import hashlib
import json
import os
from pathlib import Path
import subprocess

from test_windows_ee_objects import run


def main():
    root = Path(__file__).resolve().parents[2]
    os.chdir(root)
    build = root / "build-ee-windows"
    tools = build / "r5900"
    python = build / "ee-venv/Scripts/python.exe"
    converter = root / "build-llvm-to-c-windows/llvm_to_c/llvm_to_c.exe"
    clang = Path(os.environ["FOUNDATION_LLVM_SDK"]) / "bin/clang.exe"
    native = build / "autotests-native"
    c23 = build / "autotests-c23"
    comparison = build / "autotest-comparison"
    comparison.mkdir()
    receipt = tools / "autotest-tools.json"
    revision = subprocess.check_output(
        ["git", "rev-parse", "HEAD"], text=True).strip()
    hashes = {
        name: hashlib.sha256((tools / f"{name}.exe").read_bytes()).hexdigest()
        for name in ("ee_recomp", "ee_game_runner")
    }
    receipt.write_text(json.dumps({
        "runtime_revision": revision,
        "native_tool_sha256": hashes,
    }, indent=2) + "\n", encoding="utf-8")

    patterns = os.environ['AUTOTEST_PATTERNS'].split()
    expected = int(os.environ['AUTOTEST_EXPECT'])
    if not patterns or expected <= 0:
        raise ValueError('Invalid autotest shard selection')
    common = [python, "tools_r5900/run_ps2autotests.py",
              "--build-dir", tools, "--prebuilt-manifest", receipt,
              "--jobs", "2", "--emit-jobs", "1", "--timeout-seconds", "180", "--report-only", *patterns]
    run(*common, "--output", native)
    run(*common, "--output", c23, "--llvm-to-c", converter, "--clang", clang)
    run(python, "tools_r5900/compare_ps2autotests.py",
        "--native", native, "--c23", c23, "--expect", str(expected),
        "--failure-log-lines", "40",
        "--output", comparison / "autotest-comparison.json")


    # The fresh C23 work root must never contain native guest artifacts.
    manifest = json.loads((root / "tools_r5900/ps2autotests_manifest.json").read_text(
        encoding="utf-8"))
    import sys
    sys.path.insert(0, str(root / "tools_r5900"))
    from run_ps2autotests import select_tests
    cases = select_tests(manifest["tests"], patterns)
    if len(cases) != expected:
        raise RuntimeError("Windows autotest shard count differs from manifest")
    for case in cases:
        work = c23 / "work-c23" / case["name"]
        if not work.is_dir():
            raise RuntimeError(f"Missing C23 work directory: {work}")
        for artifact in ("objects", "translation-cache.json", "game-translated.dll"):
            if (work / artifact).exists():
                raise RuntimeError(f"Native guest artifact in C23 work: {work / artifact}")


if __name__ == "__main__":
    main()
