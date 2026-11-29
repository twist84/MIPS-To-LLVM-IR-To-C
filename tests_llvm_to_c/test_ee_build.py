"""Exercise the production EE object emitter using real lowering fixtures."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

inventory, runtime, converter = (Path(value).resolve() for value in sys.argv[1:4])
clang = sys.argv[4]
root = Path(__file__).resolve().parents[1]
emitter = root / "tools_r5900" / "verify_ir.py"
driver = Path(__file__).with_name("ee_driver.cpp")
include = root / "r5900" / "include"
cases = {
    "scalar": "guest_scalar_specialize_test",
    "control": "guest_alu_count_run",
    "checked-add": "guest_checked_exception_test",
    "cop1-matrix_chain": "guest_fpu_compare_test",
    "mmi-o0": "guest_mmi_transfer_test",
    "vu0-lqc2_vf6": "guest_vu0_transfer_test",
}


def run(*args):
    subprocess.run([str(arg) for arg in args], check=True, timeout=180)


def refuse(*args):
    result = subprocess.run([str(arg) for arg in args], capture_output=True, text=True)
    assert result.returncode != 0, result.stdout
    return result.stderr


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


with tempfile.TemporaryDirectory(prefix="ee-production-c23-") as temp:
    work = Path(temp)
    inputs = [inventory / (name + ".ll") for name in cases]
    common = [sys.executable, emitter, *inputs, "--emit-opt=2"]
    native, c23 = work / "native", work / "c23"
    options = [f"--llvm-to-c={converter}", f"--clang={clang}"]
    run(*common, f"--emit-dir={native}")
    run(*common, f"--emit-dir={c23}", *options)
    a = json.loads((native / "objects.json").read_text())
    b = json.loads((c23 / "objects-c23.json").read_text())
    assert a["complete"] and b["complete"] and b["backend"] == "c23"
    assert a["object_count"] == b["object_count"] == len(cases)
    assert b["converter_sha256"] == digest(converter)
    for row_a, row_b in zip(a["objects"], b["objects"]):
        for key in ("input", "object", "ir_sha256", "defined_symbols"):
            assert row_a[key] == row_b[key], key
        assert digest(c23 / row_b["c_source"]) == row_b["c_sha256"]
        assert digest(c23 / row_b["object"]) == row_b["sha256"]
        assert digest(c23 / row_b["input"]) == row_b["ir_sha256"]
        name = Path(row_b["object"]).stem
        transcripts = []
        for label, folder in (("llvm", native), ("c23", c23)):
            exe = work / f"{name}-{label}"
            run("c++", "-std=c++23", "-O2", "-I", include, "-I", include / "ee",
                "-I", root / "r5900" / "src" / "runtime",
                f"-DLLVM_TO_C_GUEST={cases[name]}", driver, folder / row_b["object"],
                runtime, "-pthread", "-ldl", "-o", exe)
            transcripts.append(subprocess.check_output([str(exe), name], timeout=60))
        assert len(transcripts[0].splitlines()) == 1024
        assert transcripts[0] == transcripts[1], name
    receipt = c23 / "objects-c23.json"
    before = digest(receipt)
    assert "refuses" in refuse(*common, f"--emit-dir={c23}")
    assert "fresh" in refuse(*common, f"--emit-dir={c23}", *options)
    assert "fresh" in refuse(*common, f"--emit-dir={native}", *options)
    assert digest(receipt) == before
    assert not (c23 / "objects.json").exists()
    failed = work / "failed"
    refuse(*common, f"--emit-dir={failed}", "--llvm-to-c=/usr/bin/false", f"--clang={clang}")
    assert not failed.exists()
    refuse(*common, f"--emit-dir={failed}", f"--llvm-to-c={converter}", "--clang=/usr/bin/false")
    assert not failed.exists()
    refuse(*common, f"--emit-dir={failed}", *options, "--incremental")
    assert not failed.exists()
print("EE production object emission: 6 modules, 6144 differential cases, atomic refusal PASS")
