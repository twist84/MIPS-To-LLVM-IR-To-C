"""Production full discovery and size comparison on a synthetic ELF."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

recomp, converter, clang = sys.argv[1:]
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tests_r5900" / "tools"))
from test_recomp_discovery_cache import make_elf

with tempfile.TemporaryDirectory(prefix="c23-production-audit-") as temp:
    work = Path(temp)
    elf = work / "fixture.elf"
    make_elf(elf)
    original = hashlib.sha256(elf.read_bytes()).hexdigest()
    output = work / "comparison"
    command = [sys.executable, root / "tools_r5900" / "compare_ee_c23_inventory.py",
               elf, "--ee-recomp", recomp, "--llvm-to-c", converter, "--clang", clang,
               "--out", output, "--jobs", "2"]
    subprocess.run([str(arg) for arg in command], check=True, timeout=240)
    report = json.loads((output / "comparison.json").read_text())
    assert report["complete"] and report["module_count"] == 2
    assert len(report["ir_hashes"]) == 2 and report["unique_guest_pcs"] > 0
    for backend in ("llvm", "c23"):
        values = report["backends"][backend]
        for key in ("object_bytes", "object_executable_bytes", "library_bytes", "library_executable_bytes"):
            assert values[key] > 0
        assert (output / backend / "link" / "game.so").is_file()
    assert report["backends"]["c23"]["generated_c_bytes"] > 0
    assert set(report["stages"]) == {"discovery", "llvm_emit", "llvm_link", "c23_emit", "c23_link"}
    assert hashlib.sha256(elf.read_bytes()).hexdigest() == original
    before = (output / "comparison.json").read_bytes()
    result = subprocess.run([str(arg) for arg in command], capture_output=True, text=True)
    assert result.returncode != 0 and "fresh output" in result.stderr
    assert (output / "comparison.json").read_bytes() == before
    print(json.dumps({key: report["backends"][key]["library_bytes"] for key in ("llvm", "c23")}))
print("Production EE inventory: full discovery, exact IR/symbol parity, linked sizes and refusal PASS")
