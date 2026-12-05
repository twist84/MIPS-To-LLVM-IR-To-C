"""Compare native BOOT2 resolution against the existing Python implementation."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from resolve_ps2_boot import resolve_boot_elf


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0

    def compare(root, expected=None):
        nonlocal count
        try:
            reference = resolve_boot_elf(root)
        except (ValueError, OSError):
            reference = None
        result = subprocess.run([str(cli), "resolve-boot", str(root)],
                                capture_output=True, encoding="utf-8", errors="replace")
        assert reference == expected, (root, reference, expected)
        if reference is None:
            assert result.returncode == 1 and not result.stdout, result
        else:
            assert result.returncode == 0 and not result.stderr, result
            assert Path(result.stdout.strip()) == reference, result
        count += 1

    with tempfile.TemporaryDirectory(prefix="native-boot-") as folder:
        root = Path(folder).resolve() / "Disc with spaces \u00e9"
        sub = root / "SubDir"
        sub.mkdir(parents=True)
        cnf = root / "system.cnf"
        elf = sub / "Slus_214.42"
        elf.write_bytes(b"fixture")
        for content in (b"BOOT2 = cdrom0:\\SUBDIR\\SLUS_214.42;1\r\n",
                        b' boot2 = "CDROM0:/subdir/slus_214.42;1" \n',
                        b"BOOT2=cdrom0:SubDir/Slus_214.42\n",
                        b"VER=1.00\x1eBOOT2=cdrom0:/SubDir/Slus_214.42;1"):
            cnf.write_bytes(content)
            compare(root, elf)
        versioned = elf.with_name(elf.name + ";1")
        elf.rename(versioned)
        compare(root, versioned)
        elf.write_bytes(b"ambiguous")
        compare(root)
        elf.unlink()
        for content in (b"BOOT2=cdrom0:/SubDir/../SYSTEM.CNF;1",
                        b"BOOT2=host:/SubDir/Slus_214.42;1",
                        b"BOOT2=cdrom0:/SubDir/Slus_214.42;x",
                        b"BOOT2=cdrom0:/SubDir/Missing.ELF;1",
                        b"BOOT2=cdrom0:/SubDir//Slus_214.42;1",
                        b"BOOT2=cdrom0:/SubDir/Slus_214.42;1\nBOOT2=cdrom0:/SubDir/Slus_214.42;1",
                        b"VER=1.00", b"BOOT2=", b"BOOT2=cdrom0:",
                        b"BOOT2=cdrom0:/bad?name", b"BOOT2=cdrom0:/bad name",
                        b"BOOT2=cdrom0:/" + b"a/" * 16 + b"b",
                        b"BOOT2=cdrom0:/" + b"x" * 129, b"\xff"):
            cnf.write_bytes(content)
            compare(root)
        cnf.write_bytes(b"BOOT2=cdrom0:/SubDir/Slus_214.42;1")
        compare(root, versioned)
        duplicate = root / "SYSTEM.CNF"
        if not duplicate.exists():
            duplicate.write_bytes(cnf.read_bytes())
            compare(root)
            duplicate.unlink()
        outside = Path(folder) / "outside.elf"
        outside.write_bytes(b"outside")
        alias = sub / "Alias.elf"
        cnf.write_bytes(b"BOOT2=cdrom0:/SubDir/Alias.elf")
        try:
            alias.symlink_to(outside)
        except (OSError, NotImplementedError):
            pass
        else:
            compare(root)
            alias.unlink()
        unicode_alias = sub / "\u212a.elf"
        unicode_alias.write_bytes(b"unicode casefold")
        cnf.write_bytes(b"BOOT2=cdrom0:/SubDir/K.elf")
        compare(root, unicode_alias)
        ascii_alias = sub / "K.elf"
        if not ascii_alias.exists():
            ascii_alias.write_bytes(b"duplicate casefold")
            compare(root)
        compare(root / "missing")
        assert versioned.read_bytes() == b"fixture"
    print(f"native BOOT2 differential: {count} cases passed")


if __name__ == "__main__":
    main()
