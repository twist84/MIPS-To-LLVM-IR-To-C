"""Exercise one real runner with EE, IOP and VU1 C23 artifacts."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

build, iop_build, converter = (Path(arg).resolve() for arg in sys.argv[1:4])
clang = sys.argv[4]
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tests_r5900" / "tools"))
from test_game_runner import make_elf, make_sif_guest_irx

def run(*args):
    subprocess.run([str(arg) for arg in args], check=True, timeout=900)

with tempfile.TemporaryDirectory(prefix="c23-runtime-bundle-") as temp:
    work = Path(temp)
    elf = work / "fixture.elf"
    make_elf(elf)
    iop_capture = work / "iop"
    iop_capture.mkdir()
    data = struct.pack("<III", 0x2408002a, 0x03e00008, 0)
    digest = 14695981039346656037
    for byte in data:
        digest = ((digest ^ byte) * 1099511628211) & 0xffffffffffffffff
    (iop_capture / "fixture.bin").write_bytes(data)
    (iop_capture / "fixture.json").write_text(json.dumps({
        "name": "fixture", "base": 0x10000, "hash": f"{digest:016x}",
        "text_size": len(data), "exports": [0x10000]
    }))
    vu1_capture = work / "vu1"
    run(build / "ee_vu1_aot_fixture", "capture", vu1_capture)
    bundle = work / "bundle"
    run(sys.executable, root / "tools_r5900" / "prepare_c23_aot.py", elf,
        "--iop-build", iop_build, "--vu1-build", build,
        "--iop-capture", iop_capture, "--vu1-capture", vu1_capture,
        "--out", bundle, "--llvm-to-c", converter, "--clang", clang, "--jobs", "2")
    irx = work / "guest.irx"
    make_sif_guest_irx(irx)
    report = work / "report.json"
    command = [sys.executable, root / "tools_r5900" / "run_game.py", elf,
               "--build-dir", build, "--work-dir", work / "ee", "--llvm-to-c", converter,
               "--clang", clang, "--c23-aot-bundle", bundle, "--max-dispatches=8",
               "--iop-irx", irx, "--report", report]
    result = subprocess.run([str(arg) for arg in command], capture_output=True,
                            text=True, timeout=240)
    output = result.stdout + result.stderr
    assert "EE backend=c23" in output, output
    assert "IOP AOT: loaded 1 translated module(s)" in output, output
    assert "VU1 AOT: 3 native programs loaded" in output, output
    assert report.is_file(), output
    assert json.loads(report.read_text())["dispatches"] >= 1
    library = bundle / "iop" / "modules" / "fixture.so"
    library.write_bytes(b"tampered")
    failed = subprocess.run([str(arg) for arg in command], capture_output=True, text=True)
    assert failed.returncode == 1 and "artifact inventory mismatch" in failed.stderr
print("C23 runtime bundle: EE execution, IOP loader, static VU1 registration and refusal PASS")
