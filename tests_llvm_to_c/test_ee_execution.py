"""Execute production EE IR and its generated C against the same real runtime."""
from pathlib import Path
import json
import subprocess
import sys

inventory = Path(sys.argv[1]).resolve()
runtime = Path(sys.argv[2]).resolve()
clang = sys.argv[3]
root = Path(__file__).resolve().parents[1]
driver = Path(__file__).with_name("ee_driver.cpp")
include = root / "r5900" / "include"
cases = {
    "scalar": "guest_scalar_specialize_test",
    "control": "guest_alu_count_run",
    "checked-add": "guest_checked_exception_test",
    "checked-dadd-delay": "guest_checked_exception_test",
    "cop1-c_eq": "guest_fpu_compare_test",
    "cop1-cvt_w": "guest_fpu_compare_test",
    "cop1-cvt_s_w": "guest_fpu_compare_test",
    "cop1-add_s": "guest_fpu_compare_test",
    "cop1-mul_s": "guest_fpu_compare_test",
    "cop1-div_s": "guest_fpu_compare_test",
    "cop1-rsqrt_s": "guest_fpu_compare_test",
    "cop1-matrix_chain": "guest_fpu_compare_test",
    "mmi-o0": "guest_mmi_transfer_test",
    "mmi-o3": "guest_mmi_transfer_test",
}

# All established EE/COP1 modules are mandatory, including the expanded
# 37 COP1 modes. VU0 uses the same EE entry ABI; VU1 has a separate gate.
report = json.loads((inventory / "inventory.json").read_text())
for name, row in report["fixtures"].items():
    if name.startswith("cop1-"):
        assert row["converted"], (name, row["first_blocker"])
        cases[name] = "guest_fpu_compare_test"
    elif name.startswith("vu0-"):
        assert row["converted"], (name, row["first_blocker"])
        cases[name] = "guest_vu0_transfer_test"
assert len(cases) == 93

def run(*args):
    subprocess.run(args, check=True)

for name, symbol in cases.items():
    expected = None
    for opt in ("-O0", "-O2"):
        for label, extension in (("llvm", ".ll"), ("c", ".c")):
            source = inventory / (name + extension)
            obj = inventory / f"{name}-{label}-{opt[2:]}.o"
            executable = obj.with_suffix(".test")
            flags = ["-std=c23"] if label == "c" else ["-Wno-override-module"]
            run(clang, *flags, opt, "-c", str(source), "-o", str(obj))
            run("c++", "-std=c++23", "-O2", "-I", str(include),
                "-I", str(include / "ee"), "-I", str(root / "r5900" / "src" / "runtime"),
                f"-DLLVM_TO_C_GUEST={symbol}",
                str(driver), str(obj), str(runtime), "-pthread", "-ldl",
                "-o", str(executable))
            actual = subprocess.check_output([str(executable), name], timeout=60)
            rows = actual.splitlines()
            assert len(rows) == 1024, (name, label, opt, len(rows))
            if expected is None:
                expected = rows
            elif rows != expected:
                first = next(i for i, (a, b) in enumerate(zip(expected, rows)) if a != b)
                fields = [(k, a, b) for k, (a, b) in enumerate(
                    zip(expected[first].split(), rows[first].split())) if a != b]
                raise AssertionError(f"{name} {label} {opt}: case {first}, fields {fields[:8]}")
            print(f"{name} {label} {opt}: 1024 cases PASS", flush=True)
print("EE differential execution: 44032 cases, 132096 comparisons PASS")
print("VU0 differential execution: 51200 cases, 153600 comparisons PASS")
