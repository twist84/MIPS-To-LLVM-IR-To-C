"""Check full-inventory audit coverage and explicit failure attribution."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

converter, clang = sys.argv[1:]
script = Path(__file__).resolve().parents[1] / "tools_r5900" / "audit_c23_inventory.py"
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    source = root / "source"
    source.mkdir()
    (source / "valid.ll").write_text("define i32 @f(i32 %x) { ret i32 %x }\n")
    (source / "unsupported.ll").write_text("define i32 @f(ptr %p) { %v = load volatile i32, ptr %p ret i32 %v }\n")
    (source / "invalid.ll").write_text("not LLVM IR\n")
    before = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in source.iterdir()}
    common = [sys.executable, str(script), "--inventory", f"mixed={source}",
              "--llvm-to-c", converter, "--clang", clang, "--jobs", "2"]
    out = root / "audit"
    result = subprocess.run([*common, "--out", str(out)], capture_output=True, text=True)
    assert result.returncode == 1, result.stdout + result.stderr
    report = json.loads((out / "inventory.json").read_text())
    assert report["inputs_unchanged"] and report["summary"]["modules"] == 3
    assert report["summary"]["statuses"] == {"passed": 1, "conversion_failed": 1, "invalid_ir_or_inventory_failure": 1}
    rows = {row["module"]: row for row in report["modules"]}
    assert rows["valid.ll"]["c23_object_bytes"] > 0
    assert rows["valid.ll"]["native_object_bytes"] > 0
    assert rows["valid.ll"]["stages"]["c23_compile"]["peak_rss_kib"] > 0
    assert rows["unsupported.ll"]["native_object_bytes"] > 0
    assert "volatile load" in rows["unsupported.ll"]["first_blocker"]
    assert "c23_compile" not in rows["unsupported.ll"]["stages"]
    assert not rows["unsupported.ll"]["partial_c_output"]
    assert before == {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in source.iterdir()}
    refused = subprocess.run([*common, "--out", str(source / "nested")], capture_output=True, text=True)
    assert refused.returncode != 0 and not (source / "nested").exists()
    refused = subprocess.run([*common, "--out", str(out)], capture_output=True, text=True)
    assert refused.returncode != 0
print("C23 inventory audit: all inputs accounted for, explicit rejection and metrics PASS")
