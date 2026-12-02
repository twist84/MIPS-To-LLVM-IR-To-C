"""Strict, read-only PNACH subset for EE extended 32-bit writes.

Parsing and selection do not apply writes to the ELF, guest RAM or caches.
"""
from dataclasses import dataclass, field
import hashlib
from pathlib import Path
import re


EE_RAM_SIZE = 32 * 1024 * 1024


@dataclass(frozen=True)
class PatchWrite:
    timing: int
    address: int
    value: int
    line: int


@dataclass
class PatchGroup:
    name: str
    metadata: dict[str, str] = field(default_factory=dict)
    writes: list[PatchWrite] = field(default_factory=list)


@dataclass
class PatchFile:
    gametitle: str
    groups: list[PatchGroup]
    sha256: str


def parse_pnach(data: bytes) -> PatchFile:
    """Fail closed on unsupported syntax rather than silently dropping writes."""
    title = ""
    groups = []
    group = None
    for number, raw in enumerate(data.decode("utf-8-sig").splitlines(), 1):
        line = raw.split("//", 1)[0].strip()
        if not line:
            continue

        def fail(message):
            raise ValueError(f"PNACH line {number}: {message}")

        if line.startswith("["):
            if not line.endswith("]") or not line[1:-1].strip():
                fail("invalid group header")
            name = line[1:-1].strip()
            if any(item.name == name for item in groups):
                fail("duplicate group")
            group = PatchGroup(name)
            groups.append(group)
            continue
        key, separator, value = line.partition("=")
        key, value = key.strip().lower(), value.strip()
        if not separator or not value:
            fail("expected nonempty key=value")
        if key == "gametitle":
            if group is not None or title:
                fail("gametitle must occur once before groups")
            title = value
        elif key in ("author", "description", "gsaspectratio"):
            if group is None or key in group.metadata:
                fail("metadata outside group or duplicate metadata")
            if key == "gsaspectratio" and value != "16:9":
                fail("unsupported aspect ratio")
            group.metadata[key] = value
        elif key == "patch":
            if group is None:
                fail("patch outside named group")
            parts = [part.strip() for part in value.split(",")]
            if len(parts) != 5:
                fail("expected five patch fields")
            timing, cpu, encoded, kind, word = parts
            if timing not in ("0", "1", "2") or cpu.upper() != "EE":
                fail("unsupported timing or CPU")
            if kind.lower() != "extended":
                fail("only extended writes are supported")
            if not all(re.fullmatch(r"[0-9a-fA-F]{8}", token) for token in (encoded, word)):
                fail("expected eight hexadecimal digits")
            code = int(encoded, 16)
            if code >> 28 != 2:
                fail("only extended type-2 (32-bit write) is supported")
            address = code & 0x0FFFFFFF
            if address % 4 or address + 4 > EE_RAM_SIZE:
                fail("unaligned or out-of-range EE RAM write")
            group.writes.append(PatchWrite(int(timing), address, int(word, 16), number))
        else:
            fail(f"unsupported directive {key!r}")
    if not groups or any(not item.writes for item in groups):
        raise ValueError("PNACH requires nonempty named patch groups")
    return PatchFile(title, groups, hashlib.sha256(data).hexdigest())


def discover_pnach(directory: Path, crc: str) -> Path | None:
    if not re.fullmatch(r"[0-9a-fA-F]{8}", crc):
        raise ValueError("expected an eight-digit ELF CRC")
    if not directory.exists():
        return None
    matches = [path for path in directory.iterdir()
               if path.name.casefold() == f"{crc}.pnach".casefold()]
    if len(matches) > 1:
        raise ValueError("ambiguous CRC patch files")
    if not matches:
        return None
    path = matches[0]
    if path.is_symlink() or not path.is_file():
        raise ValueError("patch must be a regular file")
    return path


def select_groups(patch: PatchFile, names: list[str]) -> list[PatchWrite]:
    """Explicit opt-in, preserving file order; refuse overlapping writes."""
    if len(names) != len(set(names)):
        raise ValueError("duplicate group selection")
    selected = set(names)
    unknown = selected - {group.name for group in patch.groups}
    if unknown:
        raise ValueError(f"unknown patch groups: {', '.join(sorted(unknown))}")
    writes = []
    addresses = set()
    for group in patch.groups:
        if group.name not in selected:
            continue
        for write in group.writes:
            if write.address in addresses:
                raise ValueError(f"overlapping selected write at 0x{write.address:08X}")
            addresses.add(write.address)
            writes.append(write)
    return writes
