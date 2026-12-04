"""Publish and authenticate exact revision-pinned Windows foundation inputs."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[2]
ARCHIVE = ROOT / "foundation-windows-inputs.zip"
RECEIPT = "foundation-windows-receipt.json"
FILES = (
    "build-ee-orc-windows/ee_orc/ee_orc_native.dll",
    "build-llvm-to-c-windows/llvm_to_c/llvm_to_c.exe",
    "build-llvm-to-c-windows/llvm_to_c/llvm_to_c_iop_fixture.exe",
    *("build-ee-windows/r5900/" + name for name in (
        "ee_core.lib", "ee_recomp.exe", "ee_game_runner.exe",
        "ee_scalar_specialize_ir_fixture.exe", "ee_control_flow_ir_fixture.exe",
        "ee_checked_ir_fixture.exe", "ee_mmi_ir_fixture.exe",
        "ee_fpu_compare_ir_fixture.exe", "ee_vu0_transfer_ir_fixture.exe",
        "iop_recomp.exe", "vu1_recomp.exe", "ee_vu1_ir_fixture.exe",
        "ee_vu1_aot_fixture.exe")),
)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def revision():
    return subprocess.check_output(
        ["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()


def pack():
    hashes = {}
    with zipfile.ZipFile(ARCHIVE, "x", zipfile.ZIP_DEFLATED, compresslevel=1) as archive:
        for name in FILES:
            data = (ROOT / name).read_bytes()
            hashes[name] = digest(data)
            archive.writestr(name, data)
        archive.writestr(RECEIPT, json.dumps({
            "revision": revision(), "sha256": hashes}, indent=2))


def restore():
    with zipfile.ZipFile(ARCHIVE) as archive:
        names = archive.namelist()
        if len(names) != len(FILES) + 1 or set(names) != {*FILES, RECEIPT}:
            raise ValueError("Windows foundation archive inventory mismatch")
        receipt = json.loads(archive.read(RECEIPT))
        if receipt["revision"] != revision() or set(receipt["sha256"]) != set(FILES):
            raise ValueError("Windows foundation archive revision or receipt inventory mismatch")
        for name in FILES:
            if digest(archive.read(name)) != receipt["sha256"][name]:
                raise ValueError(f"Windows foundation input hash mismatch: {name}")
            if (ROOT / name).exists():
                raise ValueError(f"Refusing to overwrite Windows foundation input: {name}")
        for name in FILES:
            path = ROOT / name
            path.parent.mkdir(parents=True, exist_ok=True)
            with path.open("xb") as stream:
                stream.write(archive.read(name))
    print(f"Authenticated {len(FILES)} Windows foundation inputs for {revision()}")


if __name__ == "__main__":
    if sys.argv[1:] == ["pack"]:
        pack()
    elif sys.argv[1:] == ["restore"]:
        restore()
    else:
        raise SystemExit("Specify pack or restore")
