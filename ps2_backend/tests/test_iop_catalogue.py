"""Compare native read-only IOP diagnostics to the Python reference."""

import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
sys.path.insert(0, str(ROOT / "tests_r5900" / "tools"))
from test_iop_disc_catalog import make_test_elf, write_mips_elf, write_irx_import_fixture
from test_iop_irx_imports import image, table
from iop_disc_catalog import build_catalog
from iop_irx_imports import scan_irx_imports


def main():
    cli = Path(sys.argv[1]).resolve()

    def call(*args, fail=False):
        result = subprocess.run([str(cli), *map(str, args)], capture_output=True,
                                text=True, encoding="utf-8")
        if fail:
            assert result.returncode != 0, result.stdout
            return
        assert result.returncode == 0, result.stderr
        return json.loads(result.stdout)

    with tempfile.TemporaryDirectory(prefix="native-iop-") as temp:
        disc = Path(temp).resolve()
        (disc / "DATA").mkdir()
        pad = disc / "padman.irx"
        arika = disc / "DATA" / "ArIkA.IrX;1"
        write_irx_import_fixture(pad)
        write_mips_elf(arika)
        elf = disc / "SLUS_214.42"
        raw = make_test_elf([
            r"cdrom0:\PADMAN.IRX;1", "cdrom0:/DATA/ARIKA.IRX;1",
            r"cdrom0:\MISSING.IRX;1", "rom0:LOADCORE.IRX",
            "cdrom0:/../escape.irx",
        ])
        # lui a0,0x10; addiu a0,a0,0x60; jal; nop.
        struct.pack_into("<4I", raw, 0x100, 0x3c040010, 0x24840060, 0x0c040000, 0)
        elf.write_bytes(raw)
        assert call("iop-disc-catalogue", elf, disc) == build_catalog(elf, disc)
        assert call("iop-bootstrap", elf, disc, "ARIKA.IRX", "PADMAN.IRX") == [
            str(arika), str(pad)]
        call("iop-bootstrap", elf, disc, "missing.irx", fail=True)
        call("iop-bootstrap", elf, disc, "rom0:LOADCORE.IRX", fail=True)
        assert call("iop-irx-imports", pad) == scan_irx_imports(pad.read_bytes())

        raw_irx = image()
        table(raw_irx, 0x120, "sysclib", [12, 13, 29])
        table(raw_irx, 0x170, "loadcore", [6, 7])
        table(raw_irx, 0x290, "fakesvc", [999])
        pad.write_bytes(raw_irx)
        assert call("iop-irx-imports", pad) == scan_irx_imports(raw_irx)
        invalid = bytearray(raw_irx)
        struct.pack_into("<I", invalid, 0x34 + 16, 0x10000)
        pad.write_bytes(invalid)
        call("iop-irx-imports", pad, fail=True)
        assert call("iop-disc-catalogue", elf, disc) == build_catalog(elf, disc)

        write_irx_import_fixture(pad)
        alias = disc / "PADMAN.IRX;1"
        write_mips_elf(alias)
        call("iop-disc-catalogue", elf, disc, fail=True)
        alias.unlink()
        pad.unlink()
        try:
            pad.symlink_to(disc / "outside.irx")
        except (OSError, NotImplementedError):
            pass
        else:
            call("iop-disc-catalogue", elf, disc, fail=True)
            pad.unlink()
        pad.write_bytes(b"not an IRX" * 8)
        call("iop-disc-catalogue", elf, disc, fail=True)

    print("native IOP catalogue: PASS")


if __name__ == "__main__":
    main()
