"""Windows production EE object gate using the hosted x64 Python 3.12."""
import os
from pathlib import Path
import re
import subprocess
import sys


def run(*args):
    command = [str(arg) for arg in args]
    print(subprocess.list2cmdline(command), flush=True)
    subprocess.run(command, check=True)


def main():
    mode = sys.argv[1] if len(sys.argv) == 2 else None
    if mode not in ('build', 'setup', 'converter', 'ee-object', 'ee-link',
                    'fixed-inventory-replay', 'live-expansion-replay', 'iop-aot',
                    'vu1-execution', 'vu1-aot', 'runtime'):
        raise SystemExit('Select a Windows foundation build or test mode')
    root = Path(__file__).resolve().parents[2]
    os.chdir(root)
    sdk = Path(os.environ["FOUNDATION_LLVM_SDK"])
    clang = sdk / "bin/clang.exe"
    cxx = sdk / "bin/clang++.exe"
    converter = root / "build-llvm-to-c-windows/llvm_to_c/llvm_to_c.exe"
    build = root / "build-ee-windows"
    wheelhouse = Path(os.environ["RUNNER_TEMP"]) / "foundation-wheels-win"
    venv = build / "ee-venv"
    build.mkdir(parents=True, exist_ok=True)
    wheelhouse.mkdir(parents=True, exist_ok=True)

    python = venv / "Scripts/python.exe"
    if mode in ("build", "setup"):
        python_root = Path(os.environ["RUNNER_TOOL_CACHE"]) / "Python"
        candidates = sorted(
            (path for path in python_root.iterdir()
             if re.fullmatch(r"3\.12\.\d+", path.name)
             and (path / "x64/python.exe").is_file()),
            key=lambda path: tuple(map(int, path.name.split("."))), reverse=True)
        if not candidates:
            raise RuntimeError("Hosted Windows Python 3.12 x64 not found")
        python = candidates[0] / "x64/python.exe"
        run(python, "-c", 'import sys, struct; assert sys.version_info[:2] == (3, 12) and struct.calcsize("P") == 8')
        run(python, "-m", "venv", venv)
        python = venv / "Scripts/python.exe"
        if not list(wheelhouse.glob("llvmlite-0.50.0-cp312-*-win_amd64.whl")):
            run(python, "-m", "pip", "download", "--only-binary=:all:", "--no-deps",
                "--dest", wheelhouse, "llvmlite==0.50.0")
        run(python, "-m", "pip", "install", "--no-index", "--find-links",
            wheelhouse, "llvmlite==0.50.0")
        if mode == "setup":
            return
        run("cmake", "-S", ".", "-B", build, "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_C_COMPILER={clang}", f"-DCMAKE_CXX_COMPILER={cxx}",
            "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL", "-DMIPS_BUILD_R5900=ON",
            "-DMIPS_BUILD_R3000A=OFF", "-DMIPS_BUILD_LLVM_TO_C=OFF",
            f"-DPython3_EXECUTABLE={python}")
        run("cmake", "--build", build, "--parallel", "2", "--target",
            "ee_scalar_specialize_ir_fixture", "ee_control_flow_ir_fixture",
            "ee_checked_ir_fixture", "ee_mmi_ir_fixture", "ee_fpu_compare_ir_fixture",
            "ee_vu0_transfer_ir_fixture", "ee_recomp", "ee_game_runner",
            "iop_recomp", "vu1_recomp", "ee_vu1_ir_fixture", "ee_vu1_aot_fixture")
        return
    fixtures = build / "r5900"
    inventory = build / "llvm-to-c-inventory"
    if mode == "converter":
        run(python, "tests_llvm_to_c/test_backend.py", converter, clang,
            converter.with_name("llvm_to_c_iop_fixture.exe"))
        run(python, "tests_llvm_to_c/test_autotest_comparison.py")
    elif mode == "ee-object":
        run(python, "tests_llvm_to_c/audit_ee_ir.py", converter, fixtures, inventory,
            clang, "--ee-object-pilot")
        run(python, "tests_llvm_to_c/test_ee_build.py", inventory,
            fixtures / "ee_core.lib", converter, clang)
    elif mode == "ee-link":
        run(python, "tests_llvm_to_c/test_ee_link.py", fixtures / "ee_recomp.exe",
            converter, clang)
    elif mode == "fixed-inventory-replay":
        run(python, "tests_llvm_to_c/test_fixed_replay.py", fixtures, converter, clang)
    elif mode == "live-expansion-replay":
        run(python, "tests_r5900/tools/test_ee_live_jit.py", fixtures,
            root / "build-ee-orc-windows/ee_orc/ee_orc_native.dll")
        run(python, "tests_llvm_to_c/test_live_expansion.py", fixtures, converter, clang)
    elif mode == "iop-aot":
        run(python, "tests_llvm_to_c/test_iop_build.py", fixtures, converter, clang)
    elif mode == "vu1-execution":
        run(python, "tests_llvm_to_c/audit_ee_ir.py", converter, fixtures, inventory,
            clang, "--vu1-only")
        run(python, "tests_llvm_to_c/test_vu1_execution.py", inventory, clang)
    elif mode == "vu1-aot":
        run(python, "tests_llvm_to_c/test_vu1_build.py", fixtures, converter, clang)
    elif mode == "runtime":
        run(python, "tests_llvm_to_c/test_runtime_bundle.py", fixtures, fixtures,
            converter, clang)


if __name__ == "__main__":
    main()
