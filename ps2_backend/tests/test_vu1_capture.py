"""Independent filename FNV/SHA-256 and read-only VU1 capture inventory checks."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def fnv(data):
    value = 14695981039346656037
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return value


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="vu1-capture-") as temp:
        root = Path(temp).resolve()
        capture = root / "Capture with spaces"
        capture.mkdir()
        command = [str(cli), "vu1-capture-plan", str(capture)]

        def refuse():
            result = subprocess.run(command, capture_output=True)
            assert result.returncode != 0 and not result.stdout, result

        refuse()
        expected = []
        for pc, slot, byte in ((0x730, 0, 17), (0x130, 15, 83)):
            data = bytes([byte]) * 16384
            name = f"{pc:04x}-{fnv(data):016x}-{slot}.bin"
            (capture / name).write_bytes(data)
            expected.append(dict(capture=name, capture_sha256=hashlib.sha256(data).hexdigest(), entry_pc=pc))
        (capture / "note.txt").write_text("ignored non-capture evidence", encoding="utf-8")
        before = {p.name: p.read_bytes() for p in capture.iterdir()}
        result = subprocess.run(command, capture_output=True, check=True)
        plan = json.loads(result.stdout)
        assert plan["schema"] == "ps2-native-vu1-capture-plan-v1"
        assert Path(plan["capture"]) == capture
        assert not plan["runtime_launch_allowed"]
        assert plan["programs"] == sorted(expected, key=lambda row: row["capture"])
        assert before == {p.name: p.read_bytes() for p in capture.iterdir()}
        target = capture / expected[0]["capture"]
        target.write_bytes(bytes(16384))
        refuse()
        target.write_bytes(before[target.name][:-1])
        refuse()
        target.write_bytes(before[target.name])
        data = bytes(16384)
        for name in ("invalid.bin", f"0001-{fnv(data):016x}-0.bin",
                     f"4000-{fnv(data):016x}-0.bin", f"0000-{fnv(data):016x}-16.bin"):
            invalid = capture / name
            invalid.write_bytes(data)
            refuse()
            invalid.unlink()
        assert before == {p.name: p.read_bytes() for p in capture.iterdir()}
        link = capture / f"0000-{fnv(data):016x}-0.bin"
        external = root / "external.bin"
        external.write_bytes(data)
        try:
            link.symlink_to(external)
        except OSError:
            pass
        else:
            refuse()
            link.unlink()
        assert json.loads(subprocess.run(command, capture_output=True, check=True).stdout) == plan
    print("VU1 capture inventory differential passed")


if __name__ == "__main__":
    main()
