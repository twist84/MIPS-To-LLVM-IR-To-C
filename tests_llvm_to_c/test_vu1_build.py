"""Build production VU1 static captures with native LLVM and C23; test real dispatch."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

build, converter = (Path(value).resolve() for value in sys.argv[1:3])
clang = sys.argv[3]
root = Path(__file__).resolve().parents[1]
builder = root / "tools_r5900" / "build_vu1_aot.py"
fixture = root / "tests_r5900" / "smoke" / "ee_vu1_aot_fixture.cpp"
include = root / "r5900" / "include"
runtime_headers = root / "r5900" / "src" / "runtime"


def run(*args):
    subprocess.run([str(arg) for arg in args], check=True, timeout=180)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


with tempfile.TemporaryDirectory(prefix="vu1-static-c23-") as directory:
    work = Path(directory)
    capture = work / "capture"
    run(build / "ee_vu1_aot_fixture", "capture", capture)
    assert len(list(capture.glob("*.bin"))) == 4
    common = [sys.executable, builder, "--build-dir", build,
              "--capture", capture, "--static-only", "--opt", "3",
              "--jobs", "2", "--clang", clang]
    receipts = {}
    for backend in ("llvm", "c23"):
        out = work / backend
        command = [*common, "--out", out]
        if backend == "c23":
            command += ["--llvm-to-c", converter]
        run(*command)
        receipt = json.loads((out / "vu1-static-receipt.json").read_text())
        receipts[backend] = receipt
        assert receipt["backend"] == backend and receipt["table_backend"] == "llvm"
        assert len(receipt["programs"]) == 3 and len(receipt["interpreter_only"]) == 1
        objects = [out / "table.o"]
        for index, row in enumerate(receipt["programs"]):
            assert digest(out / "ir" / f"program_{index}.ll") == row["ir_sha256"]
            obj = out / row["object"]
            assert digest(obj) == row["object_sha256"]
            if backend == "c23":
                assert digest(out / "c" / f"program_{index}.c") == row["c_sha256"]
            objects.append(obj)
        exe = work / f"test-{backend}"
        run("c++", "-std=c++23", "-O2", "-DLLVM_TO_C_VU1_STATIC_TEST",
            "-I", include, "-I", include / "ee", "-I", runtime_headers,
            fixture, *objects, build / "libee_core.a", "-pthread", "-ldl", "-o", exe)
        run(exe, "run-static", out)
        print(f"VU1 static {backend}: real dispatcher and worker PASS", flush=True)
    assert receipts["c23"]["converter_sha256"] == digest(converter)
    fields = ("capture", "capture_sha256", "entry_pc", "ir_sha256")
    assert [tuple(row[key] for key in fields) for row in receipts["llvm"]["programs"]] == [
        tuple(row[key] for key in fields) for row in receipts["c23"]["programs"]]
    assert receipts["llvm"]["interpreter_only"] == receipts["c23"]["interpreter_only"]
    existing = work / "c23"
    before = digest(existing / "vu1-static-receipt.json")
    refused = subprocess.run([str(arg) for arg in [*common, "--out", existing]],
                             capture_output=True, text=True)
    assert refused.returncode != 0 and "backend changed" in refused.stderr, refused.stderr
    assert digest(existing / "vu1-static-receipt.json") == before
    # A converter failure must never publish a partial static inventory.
    failed = work / "failed"
    refused = subprocess.run([str(arg) for arg in [*common, "--out", failed,
                              "--llvm-to-c", "/usr/bin/false"]], capture_output=True, text=True)
    assert refused.returncode != 0 and not failed.exists(), refused.stderr
print("VU1 static AOT build integration: matched captures, dispatch and atomic refusal PASS")
