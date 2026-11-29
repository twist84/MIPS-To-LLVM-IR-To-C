"""Parent-owned tooling and PCSX2-compatible per-ELF output layout."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

TOOLS_DIR = Path(__file__).resolve().parent
WORKSPACE_DIR = TOOLS_DIR.parent
SOURCE_DIR = WORKSPACE_DIR / "r5900"
GENERATED_DIR = WORKSPACE_DIR / "generated"
RUNTIME_DIR = WORKSPACE_DIR / "runtime"


def pcsx2_crc(data):
    """PCSX2 ElfObject::GetCRC: XOR complete little-endian u32 words."""
    value = 0
    for (word,) in struct.iter_unpack("<I", memoryview(data)[:len(data) & ~3]):
        value ^= word
    return value


def game_identity(elf):
    elf = Path(elf)
    data = elf.read_bytes()
    name = re.sub(r"[^A-Z0-9._-]", "_", elf.name.upper()).strip(".")[:120].rstrip(".")
    if not name:
        name = "ELF"
    if re.fullmatch(r"CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9]", name.split(".")[0]):
        name = "_" + name
    crc = pcsx2_crc(data)
    return f"{name}_{crc:08X}", {
        "crc": f"{crc:08X}",
        "sha256": hashlib.sha256(data).hexdigest(),
        "size": len(data),
    }


def check_identity(directory, identity):
    marker = directory / "elf-identity.json"
    if marker.exists() and json.loads(marker.read_text(encoding="utf-8")) != identity:
        raise ValueError(f"ELF checksum/name collision: {directory}; refusing to mix inventories")
    return marker


def claim_identity(directory, identity):
    marker = check_identity(directory, identity)
    if not marker.exists():
        directory.mkdir(parents=True, exist_ok=True)
        if any(directory.iterdir()):
            raise ValueError(f"unidentified game directory: {directory}")
        try:
            with marker.open("x", encoding="utf-8") as stream:
                json.dump(identity, stream, indent=2)
                stream.write("\n")
        except FileExistsError:
            check_identity(directory, identity)


def game_directory(elf, *, claim=False):
    key, identity = game_identity(elf)
    directory = GENERATED_DIR / key
    runtime = RUNTIME_DIR / key
    # Both directories authenticate their owner independently: removing
    # generated code must not mix diagnostics and recovery data across ELF revisions.
    check_identity(directory, identity)
    check_identity(runtime, identity)
    if claim:
        claim_identity(runtime, identity)
        claim_identity(directory, identity)
        for name in ("memcards", "patches"):
            (RUNTIME_DIR / name).mkdir(exist_ok=True)
    return directory


def default_game_directory(elf=None, *, claim=False):
    if elf is None:
        from resolve_ps2_boot import resolve_boot_elf
        elf = resolve_boot_elf(WORKSPACE_DIR / "PS2_GAME")
    return game_directory(elf, claim=claim)


def is_default_ee(work):
    work = Path(work).resolve()
    return (work.name == "ee" and work.parent.parent == GENERATED_DIR.resolve()
            and re.fullmatch(r".+_[0-9A-F]{8}", work.parent.name) is not None)


def canonical_ee(elf, work=None, *, claim=True):
    if work is not None and not is_default_ee(work):
        return Path(work).resolve()
    expected = game_directory(elf, claim=False) / "ee"
    if work is not None and Path(work).resolve() != expected.resolve():
        raise ValueError(f"EE directory does not match ELF identity: {work}")
    if claim:
        game_directory(elf, claim=True)
    return expected


def game_runtime_dir(work):
    work = Path(work).resolve()
    for path in (work, *work.parents):
        if is_default_ee(path):
            return RUNTIME_DIR / path.parent.name
    return work


def history_dir(work):
    return (game_runtime_dir(work) / "recovery" / "ee-known-manifests"
            if is_default_ee(work) else Path(work).parent / "ee-known-manifests")


def tools_dir(source_root):
    source_root = Path(source_root)
    if source_root.resolve() == SOURCE_DIR.resolve():
        return TOOLS_DIR
    return source_root / "tools"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--claim", action="store_true",
                        help="Claim the generated directory using the full SHA-256")
    args = parser.parse_args()
    try:
        print(game_directory(args.elf, claim=args.claim).name)
    except (OSError, ValueError) as error:
        parser.exit(1, f"ELF output identity refused: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
