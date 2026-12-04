#!/usr/bin/env python3
"""Test discovery persistence and admission without retail inputs."""
import hashlib
import json
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_jit_discovery import DiscoveryJournal
from test_recomp_discovery_cache import make_elf


def reject(action, expected):
    try:
        action()
    except ValueError as error:
        assert expected in str(error), str(error)
    else:
        raise AssertionError("unexpected discovery admission")


def main():
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        elf, path = root / "synthetic.elf", root / "journal.json"
        make_elf(elf)
        sources = {"ELF": hashlib.sha256(elf.read_bytes()).hexdigest(), "lowerer": "test"}
        journal = DiscoveryJournal(path, elf, sources)
        entry = 0x100040
        words = [(entry + offset, journal.word(entry + offset)) for offset in (0, 4, 8)]
        ir = hashlib.sha256(b"synthetic emitter IR").hexdigest()
        assert journal.pending(set()) == []
        reject(lambda: journal.record(entry, [(entry, 0)], ir), "differs")
        reject(lambda: journal.record(entry, words[1:], ir), "missing entry")
        reject(lambda: journal.record(entry, words[::-1], ir), "differs")
        assert not path.exists()
        assert journal.record(entry, words, ir)
        raw = path.read_bytes()
        assert not journal.record(entry, words, ir)
        reject(lambda: journal.record(entry, words, "0" * 64), "conflicting")
        assert path.read_bytes() == raw
        reloaded = DiscoveryJournal(path, elf, sources)
        assert reloaded.pending(set()) == [entry]
        assert reloaded.pending({entry}) == []
        assert path.read_bytes() == raw
        reject(lambda: DiscoveryJournal(path, elf, dict(sources, lowerer="other")), "identity")
        changed = root / "changed.elf"
        make_elf(changed, change=True)
        reject(lambda: DiscoveryJournal(path, changed, sources), "identity")
        data = json.loads(raw)
        data["entries"][0]["words"][0][1] ^= 1
        path.write_text(json.dumps(data))
        reject(lambda: DiscoveryJournal(path, elf, sources), "differs")
        path.write_bytes(raw)
        # An interrupted temporary publication is not authoritative.
        (root / ".jit-discovery-partial").write_bytes(b"{")
        assert DiscoveryJournal(path, elf, sources).pending(set()) == [entry]
        # Executable segment memory beyond file backing cannot be promoted.
        image = bytearray(elf.read_bytes())
        struct.pack_into("<I", image, 52 + 16, 0x40)
        elf.write_bytes(image)
        short = DiscoveryJournal(root / "other.json", elf, sources)
        reject(lambda: short.word(entry), "file-backed")
    print("PASS: persistent immutable EE JIT discovery journal")


if __name__ == "__main__":
    main()
