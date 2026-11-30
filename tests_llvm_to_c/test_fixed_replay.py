"""Real fixed-inventory native/C23 differential replay on a synthetic ELF."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

build, converter, clang = sys.argv[1:]
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tests_r5900" / "tools"))
from test_game_runner import make_repeated_dispatch_elf

with tempfile.TemporaryDirectory(prefix="c23-fixed-replay-") as temporary:
    work = Path(temporary)
    disc = work / "disc"
    disc.mkdir()
    elf = disc / "TEST.ELF"
    make_repeated_dispatch_elf(elf)
    (disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\TEST.ELF;1\nVER = 1.00\nVMODE = NTSC\n")
    output = work / "comparison"
    executable_suffix = ".exe" if os.name == "nt" else ""
    command = [sys.executable, root / "tools_r5900/compare_ee_c23_replay.py", elf,
               "--runner", Path(build) / f"ee_game_runner{executable_suffix}",
               "--ee-recomp", Path(build) / f"ee_recomp{executable_suffix}",
               "--llvm-to-c", converter, "--clang", clang, "--disc", disc,
               "--out", output, "--max-dispatches", "64"]
    result = subprocess.run([str(arg) for arg in command], timeout=240)
    report = json.loads((output / "replay-comparison.json").read_text())
    if result.returncode != 0:
        for backend in ("llvm", "c23"):
            for name in ("stdout.log", "stderr.log"):
                path = output / backend / name
                if path.is_file():
                    print(f"--- {backend} {name} ---")
                    for line in path.read_text(errors="replace").splitlines()[-40:]:
                        print("  " + line[:2000])
    assert result.returncode == 0, report
    assert report["complete"] and report["module_count"] > 0
    assert report["trace"]["common_samples"] > 0
    assert report["different_report_fields"] == []
    assert report["checkpoint_counts"] == [64, 64]
    assert report["expected_checkpoint_count"] == 64
    assert report["runs"]["llvm"]["dispatches"] == report["runs"]["c23"]["dispatches"] == 64
    before = (output / "replay-comparison.json").read_bytes()
    failed = subprocess.run([str(arg) for arg in command], capture_output=True, text=True)
    assert failed.returncode != 0 and "fresh output" in failed.stderr
    assert (output / "replay-comparison.json").read_bytes() == before
print("Fixed-inventory execution: native and C23 terminal/trace parity and refusal PASS")
