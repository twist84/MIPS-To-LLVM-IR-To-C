"""Independent historical ELF/COFF/PE byte-accounting oracle."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_ownership_binary import executable_segments, native_executable_sections, coff_file_payload


def guest_elf():
    data = bytearray(256)
    data[:16] = b"\x7fELF\x01\x01\x01" + bytes(9)
    struct.pack_into("<HHIIIIIHHHHHH", data, 16, 2, 8, 1, 0x100000, 52, 0, 0,
                     52, 32, 2, 0, 0, 0)
    struct.pack_into("<8I", data, 52, 1, 128, 0x100000, 0, 16, 32, 5, 4)
    struct.pack_into("<8I", data, 84, 1, 160, 0x200000, 0, 8, 16, 6, 4)
    return data


def native_elf(wide):
    stride = 64 if wide else 40
    data = bytearray(512)
    data[:16] = b"\x7fELF" + bytes((2 if wide else 1, 1, 1)) + bytes(9)
    struct.pack_into("<Q" if wide else "<I", data, 40 if wide else 32, 64)
    struct.pack_into("<HH", data, 58 if wide else 46, stride, 3)
    fmt = "<IIQQQQ" if wide else "<6I"
    struct.pack_into(fmt, data, 64 + stride, 0, 1, 6, 0, 320, 17)
    struct.pack_into(fmt, data, 64 + 2 * stride, 0, 8, 6, 0, 0, 19)
    return data


def coff(kind):
    data = bytearray(512)
    if kind == "bigobj":
        data[:4] = b"\x00\x00\xff\xff"
        struct.pack_into("<HH", data, 4, 2, 0x8664)
        data[12:28] = bytes.fromhex("c7a1bad1eebaa94baf20faf66aa4dcb8")
        struct.pack_into("<I", data, 44, 4)
        table = 56
    elif kind == "pe":
        data[:2] = b"MZ"
        struct.pack_into("<I", data, 60, 64)
        data[64:68] = b"PE\x00\x00"
        struct.pack_into("<HHIIIHH", data, 68, 0x8664, 4, 0, 0, 0, 8, 0)
        table = 96
    else:
        struct.pack_into("<HHIIIHH", data, 0, 0x8664, 4, 0, 0, 0, 0, 0)
        table = 20
    for i, (virtual, size, flags) in enumerate(((9, 16, 0x60000020),
                                               (0, 8, 0x40000040),
                                               (0, 4, 0x42000040),
                                               (0, 0, 0xc0000080))):
        pos = table + 40 * i
        struct.pack_into("<4I", data, pos + 8, virtual, 0, size, 300 + 32 * i if size else 0)
        struct.pack_into("<I", data, pos + 36, flags)
    return data


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="binary-accounting-") as temp:
        path = Path(temp).resolve() / "binary with spaces"

        def check(mode, data, expected):
            path.write_bytes(data)
            command = [str(cli), "binary-accounting", mode, str(path)]
            report = json.loads(subprocess.run(command, check=True, capture_output=True).stdout)
            assert report == dict(schema="ps2-binary-accounting-v1", mode=mode, size=len(data),
                                  sha256=hashlib.sha256(data).hexdigest(), accounting=expected,
                                  runtime_launch_allowed=False)
            assert path.read_bytes() == data

        data = guest_elf()
        check("guest", data, dict(executable_bytes=executable_segments(data)))
        for data in (native_elf(False), native_elf(True), coff("ordinary"), coff("bigobj"), coff("pe")):
            raw, virtual = native_executable_sections(data)
            check("native", data, dict(executable_bytes=raw, virtual_executable_bytes=virtual))
        for data in (coff("ordinary"), coff("bigobj")):
            check("coff-payload", data, coff_file_payload(data))

        def refuse(mode, data):
            path.write_bytes(data)
            result = subprocess.run([str(cli), "binary-accounting", mode, str(path)], capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            assert path.read_bytes() == data

        for mode in ("guest", "native", "coff-payload"):
            refuse(mode, b"")
            refuse(mode, b"\x7fELF")
        data = guest_elf()
        struct.pack_into("<I", data, 52 + 16, 999)
        refuse("guest", data)
        data = native_elf(True)
        struct.pack_into("<Q", data, 40, (1 << 64) - 1)
        refuse("native", data)
        data = coff("ordinary")
        struct.pack_into("<I", data, 20 + 20, 999)
        refuse("native", data)
        refuse("coff-payload", data)
        refuse("coff-payload", coff("pe"))
        refuse("unknown", guest_elf())
    print("Binary accounting differential passed")


if __name__ == "__main__":
    main()
