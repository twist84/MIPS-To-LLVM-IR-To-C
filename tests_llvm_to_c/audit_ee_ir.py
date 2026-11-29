"""Inventory actual R5900 emitter fixtures; incomplete lowering is reported, not hidden."""
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys

converter, fixtures, output = map(Path, sys.argv[1:4])
clang = sys.argv[4]
output.mkdir(parents=True, exist_ok=False)
converter = converter.resolve()
fixtures = fixtures.resolve()

cases = [
    ("scalar", "ee_scalar_specialize_ir_fixture", ["{ir}"]),
    ("control", "ee_control_flow_ir_fixture", ["alu_count_run", "{ir}"]),
    ("checked-add", "ee_checked_ir_fixture", ["{ir}", "add", "0"]),
    ("checked-dadd-delay", "ee_checked_ir_fixture", ["{ir}", "dadd_delay", "0"]),
    ("mmi-o0", "ee_mmi_ir_fixture", ["{ir}", "0"]),
    ("mmi-o3", "ee_mmi_ir_fixture", ["{ir}", "3"]),
]
for mode in (
    "c_f", "c_eq", "c_lt", "c_le", "cvt_w", "cvt_s_w",
    "add_s", "sub_s", "mul_s", "div_s", "adda_s", "suba_s", "mula_s",
    "madd_s", "msub_s", "madda_s", "msuba_s", "sqrt_s", "rsqrt_s",
    "max_s", "min_s", "abs_s", "neg_s", "matrix_chain",
    "mfc1", "mtc1", "cfc1", "cfc1_fcr0", "cfc1_alias15", "cfc1_alias16",
    "ctc1_fcr0", "ctc1", "ctc1_after_branch", "bc1_t_delay", "bc1_fl_annul",
    "fcr_read_low", "fcr_read_high",
):
    cases.append((f"cop1-{mode}", "ee_fpu_compare_ir_fixture", ["{ir}", mode]))

summary = Counter()
results = {}
for name, executable, arguments in cases:
    ir = output / f"{name}.ll"
    c = ir.with_suffix(".c")
    subprocess.run([str(fixtures / executable),
                    *[arg.format(ir=ir) for arg in arguments]], check=True)
    assert ir.is_file() and ir.stat().st_size
    # Inventory mode verifies each entire module before conversion.
    rows = subprocess.check_output([str(converter), "--inventory", str(ir)], text=True)
    counts = {key: int(count) for key, count in
              (line.split("\t") for line in rows.splitlines())}
    assert counts["modules"] == 1 and counts["definitions"] > 0
    summary.update(counts)
    result = subprocess.run([str(converter), str(ir), str(c)],
                            capture_output=True, text=True)
    if result.returncode == 0:
        assert c.is_file() and c.stat().st_size
        subprocess.run([clang, "-std=c23", "-O2", "-c", str(c), "-o", str(c.with_suffix(".o"))], check=True)
    else:
        assert result.returncode == 1 and result.stderr and not c.exists(), result
    results[name] = {
        "counts": counts, "ir_bytes": ir.stat().st_size,
        "converted": result.returncode == 0,
        "first_blocker": result.stderr.strip().removeprefix(f"{ir}: ")
    }
    print(name, "converted" if result.returncode == 0 else results[name]["first_blocker"])
assert summary["modules"] == len(cases)
assert summary["gep.source.struct"] > 0 and summary["opcode.getelementptr"] > 0
assert any(key.startswith("result.v") and key != "result.void" for key in results["mmi-o0"]["counts"])
report = {"modules": len(cases), "converted": sum(row["converted"] for row in results.values()),
          "aggregate_counts": dict(sorted(summary.items())), "fixtures": results}
(output / "inventory.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
print(json.dumps(report, indent=2))
for required in ("scalar", "control", "checked-add", "checked-dadd-delay", "cop1-c_eq",
                 "cop1-add_s", "cop1-mul_s", "cop1-div_s", "cop1-rsqrt_s", "cop1-matrix_chain",
                 "mmi-o0", "mmi-o3", "cop1-cvt_w", "cop1-cvt_s_w"):
    assert results[required]["converted"], results[required]["first_blocker"]
