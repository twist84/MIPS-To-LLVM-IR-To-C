"""Check native ELF fingerprints and read-only layouts against Python."""
import json
from pathlib import Path
import random
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
import r5900_layout as reference


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0
    def invoke(*args, ok=True):
        nonlocal count
        result = subprocess.run([str(cli), *map(str, args)], capture_output=True,
                                encoding="utf-8", errors="replace")
        assert result.returncode == (0 if ok else 1), result
        if not ok:
            assert not result.stdout, result
        count += 1
        return result.stdout

    with tempfile.TemporaryDirectory(prefix="native-layout-") as folder:
        workspace = Path(folder).resolve()
        reference.GENERATED_DIR = workspace / "generated"
        reference.RUNTIME_DIR = workspace / "runtime"
        elf = workspace / "Slus_214.42"
        rng = random.Random(0x21442)
        for size in [0, 1, 2, 3, 4, 55, 56, 57, 63, 64, 65, 127, 128, 129,
                     65535, 65536, 65537, 131073, 3 * 1024 * 1024 + 3]:
            elf.write_bytes(rng.randbytes(size))
            key, identity = reference.game_identity(elf)
            assert json.loads(invoke("identity", elf)) == identity
            assert invoke("layout", elf, workspace).strip() == key
        for name in ["a b.elf", "éßıﬃ.elf", "\u1f80\u0390.elf",
                     "x" * 125 + ".elf", ".hidden.elf", "x!x.elf"]:
            file = workspace / name
            file.write_bytes(b"test")
            assert invoke("layout", file, workspace).strip() == reference.game_identity(file)[0]
        assert not reference.GENERATED_DIR.exists()
        assert not reference.RUNTIME_DIR.exists()
        elf.write_bytes(b"ABCD1234!")
        key, identity = reference.game_identity(elf)
        generated = reference.GENERATED_DIR / key
        runtime = reference.RUNTIME_DIR / key
        generated.mkdir(parents=True)
        runtime.mkdir(parents=True)
        for directory in (generated, runtime):
            marker = directory / "elf-identity.json"
            marker.write_text(json.dumps(identity, indent=2) + "\n", encoding="utf-8")
            assert invoke("layout", elf, workspace).strip() == key
            marker.write_text(json.dumps(dict(reversed(list(identity.items())))), encoding="utf-8")
            assert invoke("layout", elf, workspace).strip() == key
            original = marker.read_bytes()
            for bad in (dict(identity, size=identity["size"] + 1),
                        dict(identity, size=float(identity["size"])), dict(identity, size=True),
                        dict(identity, sha256="0" * 64), dict(identity, crc="00000000"),
                        dict(identity, extra=True)):
                marker.write_text(json.dumps(bad), encoding="utf-8")
                invoke("layout", elf, workspace, ok=False)
            for bad in ('{"crc":', original.decode() + "{}", " " * 4097,
                        '{"crc":"' + identity["crc"] + '","crc":"' + identity["crc"] +
                        '","sha256":"' + identity["sha256"] + '"}'):
                marker.write_text(bad, encoding="utf-8")
                invoke("layout", elf, workspace, ok=False)
            marker.write_bytes(original)
        # PCSX2 XOR ignores order and trailing bytes; full identity must refuse
        # a different ELF with the exact same directory key.
        elf.write_bytes(b"1234ABCD?")
        assert reference.game_identity(elf)[0] == key
        invoke("layout", elf, workspace, ok=False)
        assert json.loads((generated / "elf-identity.json").read_text()) == identity
        invoke("identity", workspace / "missing.elf", ok=False)
    print(f"native ELF identity/layout differential: {count} cases passed")


if __name__ == "__main__":
    main()
