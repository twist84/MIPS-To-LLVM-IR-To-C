"""Differential coverage of the two legacy live sibling table heuristics."""
import json
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools_r5900"), str(ROOT / "tests_r5900/tools")]
from test_function_pointer_tables import PointerTableTests, run_game


def main():
    cli = Path(sys.argv[1]).resolve()
    fixture = PointerTableTests()
    fixture.setUp()
    try:
        path = fixture.image

        def strict_header():
            # The historical synthetic fixture omitted fields that the native
            # shared ET_EXEC reader correctly requires.
            data = bytearray(path.read_bytes())
            data[6] = 1
            struct.pack_into("<H", data, 16, 2)
            struct.pack_into("<I", data, 20, 1)
            struct.pack_into("<H", data, 40, 52)
            path.write_bytes(data)

        def compare(pc, limit):
            ranges = run_game.executable_segments(path)
            expected = {
                "pointer": run_game.pointer_table_siblings(path, pc, ranges, limit),
                "guarded": run_game.branch_anchored_jump_table_siblings(path, pc, ranges, limit),
            }
            result = subprocess.run([str(cli), "table-siblings", str(path), hex(pc), str(limit)],
                                    capture_output=True, text=True, encoding="utf-8")
            assert result.returncode == 0, result.stderr
            assert json.loads(result.stdout) == expected, (pc, limit, result.stdout, expected)

        strict_header()
        for pc in [*fixture.entries, 0x100150, 0x100190, 0x200020, 0x100049, 0]:
            for limit in (0, 1, 2, 16, 128):
                compare(pc, limit)
        target, _ = fixture.make_guarded_switch()
        original = path.read_bytes()
        for limit in (0, 1, 2, 128):
            compare(target, limit)
        for offset, opcode in (
            (0x208, 0x0080802d), (0x200, 0x2c610081), (0x200, 0x2c810006),
            (0x204, 0), (0x208, 0x0080182d), (0x208, 0xac800000),
            (0x20c, 0x3c030020), (0x210, 0x00031840), (0x214, 0x24a50101),
            (0x218, 0x00451821), (0x21c, 0x8c620000), (0x404, 0x200020),
            (84 + 16, 0x80),
        ):
            image = bytearray(original)
            struct.pack_into("<I", image, offset, opcode)
            path.write_bytes(image)
            compare(target, 16)
        # Deliberately stronger native requirement: zero-fill candidates
        # cannot reach native lift admission, even when legacy scans see them.
        image = bytearray(original)
        struct.pack_into("<I", image, 52 + 16, 0x150)
        path.write_bytes(image)
        result = subprocess.run([str(cli), "table-siblings", str(path), hex(target), "16"],
                                capture_output=True, text=True, encoding="utf-8")
        assert result.returncode == 0 and json.loads(result.stdout)["guarded"] == []
        for bad_limit in ("129", "-1"):
            result = subprocess.run([str(cli), "table-siblings", str(path), hex(target), bad_limit],
                                    capture_output=True)
            assert result.returncode != 0
        image = bytearray(original)
        struct.pack_into("<I", image, 52 + 16, len(image))
        path.write_bytes(image)
        result = subprocess.run([str(cli), "table-siblings", str(path), hex(target), "16"],
                                capture_output=True)
        assert result.returncode != 0
    finally:
        fixture.doCleanups()
    print("Native sibling table differential: PASS")


if __name__ == "__main__":
    main()
