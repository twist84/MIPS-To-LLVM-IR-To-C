"""Offline, file-backed ELF32 MIPS patch projection (not runtime scheduling)."""
from dataclasses import dataclass
import struct

from common.ps2_patches import EE_RAM_SIZE, PatchWrite


@dataclass(frozen=True)
class LoadSegment:
    index: int
    offset: int
    address: int
    filesz: int
    memsz: int
    flags: int


def load_segments(data: bytes):
    if (len(data) < 52 or data[:7] != b"\x7fELF\x01\x01\x01"):
        raise ValueError("expected ELF32 little-endian version-1 executable")
    (kind, machine, version, _, phoff, shoff, _, ehsize, phentsize, phnum,
     shentsize, shnum, _) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
    if kind != 2 or machine != 8 or version != 1 or ehsize != 52:
        raise ValueError("expected MIPS ET_EXEC ELF32 header")
    if phoff < ehsize or phentsize != 32 or not phnum or phnum == 0xffff:
        raise ValueError("unsupported program header layout")
    phend = phoff + phentsize * phnum
    if phend > len(data):
        raise ValueError("truncated program headers")
    protected = [(0, ehsize), (phoff, phend)]
    if shoff:
        if not shnum or shentsize != 40 or shoff + shentsize * shnum > len(data):
            raise ValueError("unsupported or truncated section headers")
        protected.append((shoff, shoff + shentsize * shnum))
    elif shnum:
        raise ValueError("missing section header table")
    segments = []
    for index in range(phnum):
        t, off, addr, _, filesz, memsz, flags, _ = struct.unpack_from(
            "<IIIIIIII", data, phoff + index * phentsize)
        if t != 1:
            continue
        if filesz > memsz or off + filesz > len(data) or addr + memsz > 2**32:
            raise ValueError(f"invalid PT_LOAD segment {index}")
        if memsz:
            segments.append(LoadSegment(index, off, addr, filesz, memsz, flags))
    if not segments:
        raise ValueError("no PT_LOAD segments")
    return segments, protected


def analyze_projection(data: bytes, writes: list[PatchWrite]) -> list[dict]:
    segments, protected = load_segments(data)
    result = []
    seen = set()
    for write in writes:
        address = write.address
        if (write.width != 4 or address < 0 or address % 4 or address + 4 > EE_RAM_SIZE or
                not 0 <= write.value <= 0xffffffff or write.timing not in (0, 1, 2)):
            raise ValueError("static projection requires aligned 32-bit EE writes")
        if address in seen:
            raise ValueError("duplicate EE word write")
        seen.add(address)
        row = {"address": f"0x{address:08X}", "new_word": f"0x{write.value:08X}",
               "timing": write.timing, "line": write.line}
        result.append(row)
        matches = [s for s in segments
                   if address < s.address + s.memsz and address + 4 > s.address]
        if len(matches) != 1:
            row["status"] = "ambiguous" if matches else "unmapped"
            continue
        s = matches[0]
        row.update(segment=s.index, executable=bool(s.flags & 1))
        if not s.address <= address or address + 4 > s.address + s.memsz:
            row["status"] = "partial_mapping"
            continue
        if address + 4 > s.address + s.filesz:
            row["status"] = "not_file_backed"
            continue
        offset = s.offset + address - s.address
        if any(offset < end and offset + 4 > start for start, end in protected):
            row["status"] = "protected_header"
            continue
        if any(other.index != s.index and other.filesz and
               offset < other.offset + other.filesz and offset + 4 > other.offset
               for other in segments):
            row["status"] = "aliased_file_offset"
            continue
        row.update(status="file_backed", file_offset=offset,
                   old_word=f"0x{struct.unpack_from('<I', data, offset)[0]:08X}")
    return result


def project_words(data: bytes, writes: list[PatchWrite]) -> tuple[bytes, list[dict]]:
    if not writes:
        raise ValueError("no selected writes")
    rows = analyze_projection(data, writes)
    blocked = [row for row in rows if row["status"] != "file_backed"]
    if blocked:
        raise ValueError("unprojectable writes: " + ", ".join(
            f"{row['address']} ({row['status']})" for row in blocked))
    output = bytearray(data)
    for row, write in zip(rows, writes):
        struct.pack_into("<I", output, row["file_offset"], write.value)
    return bytes(output), rows


def normalize_executable_writes(data: bytes, writes: list[PatchWrite]) -> tuple[list[PatchWrite], list[dict]]:
    """Project typed executable bytes into aligned instruction words.

    The returned masks describe the original PNACH byte spans, not permission
    to replace adjacent bytes in live RAM. The legacy word path is unchanged.
    """
    if not writes:
        raise ValueError("no selected writes")
    words = {}
    seen = set()
    for write in writes:
        if (write.width not in (1, 2, 4) or write.address < 0 or
                write.address + write.width > EE_RAM_SIZE or
                not 0 <= write.value < (1 << (8 * write.width)) or
                write.timing not in (0, 1, 2)):
            raise ValueError("invalid typed executable write")
        for index, value in enumerate(write.value.to_bytes(write.width, 'little')):
            address = write.address + index
            if address in seen:
                raise ValueError("overlapping executable patch bytes")
            seen.add(address)
            pc = address & ~3
            if pc not in words:
                row = analyze_projection(data, [PatchWrite(write.timing, pc, 0, write.line)])[0]
                if row['status'] != 'file_backed' or not row.get('executable', False):
                    raise ValueError(f"typed executable patch word 0x{pc:08X} is not file-backed executable memory")
                old = int(row['old_word'], 16)
                words[pc] = [old, 0, write.timing, write.line, set()]
            word = words[pc]
            if word[2] != write.timing:
                raise ValueError("mixed patch timing within an executable word")
            shift = (address - pc) * 8
            mask = 0xff << shift
            word[0] = (word[0] & ~mask) | (value << shift)
            word[1] |= mask
            word[4].add(write.line)
    normalized = [PatchWrite(word[2], pc, word[0], word[3]) for pc, word in words.items()]
    spans = [{"address": f"0x{pc:08X}", "byte_mask": f"0x{word[1]:08X}",
              "source_lines": sorted(word[4])} for pc, word in words.items()]
    return normalized, spans
