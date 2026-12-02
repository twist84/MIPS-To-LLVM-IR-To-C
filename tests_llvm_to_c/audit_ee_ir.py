"""Inventory actual R5900 emitter fixtures; incomplete lowering is reported, not hidden."""
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys

converter, fixtures, output = map(Path, sys.argv[1:4])
clang = sys.argv[4]
pilot = sys.argv[5:] == ["--ee-object-pilot"]
vu1_only = sys.argv[5:] == ["--vu1-only"]
if sys.argv[5:] and not (pilot or vu1_only):
    raise SystemExit("unknown inventory option")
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

# The completed scalar/MMI/COP1 inventory is a permanent regression
# gate. Newly inventoried vector units are reported separately until
# native execution and interpreter parity have been established.
required = tuple(name for name, _, _ in cases)

for mode in (
    "ir_vitof", "ir_vftoi", "ir_vclip", "ir_vabs", "ir_vmove_mask",
    "ir_vmr32_alias", "ir_vmul_x", "ir_vmul_empty", "ir_vmul", "ir_vadd",
    "ir_vmula_madd", "ir_vdiv_wait", "ir_vsqrt_wait",
    "bc2_f_delay", "bc2_t_delay", "bc2_fl_annul", "bc2_tl_delay",
    "qmfc2", "qmtc2", "cfc2", "ctc2", "qmfc2_vf0", "qmtc2_vf0",
    "cfc2_r", "ctc2_r", "ctc2_fbrst", "ctc2_cmsar1",
    "qmfc2_i", "qmtc2_i", "cfc2_i", "ctc2_i",
    "qmfc2_delay", "qmtc2_delay", "cfc2_delay", "ctc2_delay",
    "qmfc2_i_delay", "qmtc2_i_delay", "cfc2_i_delay", "ctc2_i_delay",
    "qmtc2_after_addiu", "ctc2_after_addiu", "cfc2_then_addiu",
    "lqc2_vf6", "sqc2_vf6", "lqc2_vf0", "sqc2_vf0",
    "lqc2_vf6_delay", "sqc2_vf6_delay", "lqc2_vf0_delay", "sqc2_vf0_delay",
):
    cases.append((f"vu0-{mode}", "ee_vu0_transfer_ir_fixture", ["{ir}", mode]))

for mode in (
    "integer", "normal", "wrap", "stores", "branches", "direct-branches",
    "branch-wrap", "acc", "acc-branches", "conversions", "flags", "q", "random",
):
    cases.append((f"vu1-{mode}", "ee_vu1_ir_fixture", ["{ir}", mode]))

if pilot:
    selected = {"scalar", "control", "checked-add", "checked-dadd-delay",
                "mmi-o0", "cop1-matrix_chain", "vu0-lqc2_vf6"}
    cases = [case for case in cases if case[0] in selected]
    assert {case[0] for case in cases} == selected
    required = tuple(name for name, _, _ in cases if not name.startswith("vu0-"))
if vu1_only:
    cases = [case for case in cases if case[0].startswith("vu1-")]
    required = ()

summary = Counter()
results = {}
for name, executable, arguments in cases:
    ir = output / f"{name}.ll"
    c = ir.with_suffix(".c")
    if sys.platform == "win32":
        executable += ".exe"
    emitted = subprocess.run([str(fixtures / executable),
                              *[arg.format(ir=ir) for arg in arguments]],
                             check=True, capture_output=True, text=True)
    assert ir.is_file() and ir.stat().st_size
    if name.startswith("vu1-"):
        # Existing production fixture runs the interpreter with identical
        # microcode before publishing IR. Preserve every state/data word.
        words = [int(word) for word in emitted.stdout.split()]
        assert len(words) == 5 + 16 + 128 + 6 + 4 + 1 + 16384, (name, len(words))
        ir.with_suffix(".interpreter.txt").write_text(emitted.stdout, encoding="utf-8")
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
if not vu1_only:
    assert summary["gep.source.struct"] > 0 and summary["opcode.getelementptr"] > 0
    assert any(key.startswith("result.v") and key != "result.void" for key in results["mmi-o0"]["counts"])
groups = {}
for group, names in (
    ("ee", required),
    ("vu0", tuple(name for name in results if name.startswith("vu0-"))),
    ("vu1", tuple(name for name in results if name.startswith("vu1-"))),
):
    groups[group] = {
        "modules": len(names),
        "converted": sum(results[name]["converted"] for name in names),
        "blockers": {name: results[name]["first_blocker"] for name in names
                     if not results[name]["converted"]},
    }
report = {"modules": len(cases), "converted": sum(row["converted"] for row in results.values()),
          "groups": groups, "aggregate_counts": dict(sorted(summary.items())), "fixtures": results}
(output / "inventory.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
print(json.dumps(report, indent=2))
# All 106 measured modules must translate and compile. Keep the
# detailed first-blocker report even when a newly required case fails.
if pilot:
    assert groups["ee"]["modules"] == 6 and groups["vu0"]["modules"] == 1
    assert groups["vu1"]["modules"] == 0
elif vu1_only:
    assert groups["ee"]["modules"] == groups["vu0"]["modules"] == 0
    assert groups["vu1"]["modules"] == 13
else:
    assert groups["ee"]["modules"] == 43
    assert groups["vu0"]["modules"] == 50
    assert groups["vu1"]["modules"] == 13
for name, row in results.items():
    assert row["converted"], (name, row["first_blocker"])
