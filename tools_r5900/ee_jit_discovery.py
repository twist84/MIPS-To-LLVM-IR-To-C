"""Persistent discovery evidence for the opt-in, immutable ELF-backed EE JIT.

The runner must supply actual live instruction words for the entire admitted
module, including delay slots. This module validates against file-backed ELF
words; it is not a substitute for the runner's live admission/invalidation.
Call under the existing exclusive EE work-directory lock.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import tempfile


SCHEMA = "ee-jit-discovery-v1"
MAX_ENTRIES = 4096
MAX_WORDS = 65536
MAX_BYTES = 64 * 1024 * 1024


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def stable_json(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":")).encode("ascii")


class DiscoveryJournal:
    def __init__(self, path, elf, ir_sources):
        self.path = Path(path)
        self.image = Path(elf).read_bytes()
        self.identity = {"elf_sha256": digest(self.image),
                         "lowering_sha256": digest(stable_json(ir_sources)),
                         "patch": "none"}
        data = self.image
        if len(data) < 52 or data[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<H", data, 18)[0] != 8:
            raise ValueError("expected little-endian MIPS ELF32")
        offset, = struct.unpack_from("<I", data, 28)
        stride, count = struct.unpack_from("<HH", data, 42)
        if stride < 32 or offset + stride * count > len(data):
            raise ValueError("invalid ELF program table")
        self.segments = []
        for index in range(count):
            kind, pos, va, _, size, mem, flags, _ = struct.unpack_from(
                "<8I", data, offset + stride * index)
            if kind == 1:
                if size > mem or pos + size > len(data) or va + mem > 2**32:
                    raise ValueError("invalid ELF load range")
                self.segments.append((va, va + mem, pos, size, flags))
        self.entries = self.read()

    def word(self, pc):
        if type(pc) is not int or not 0 < pc <= 0xfffffffc or pc & 3:
            raise ValueError("invalid guest instruction PC")
        owners = [(lo, pos, size, flags) for lo, hi, pos, size, flags in self.segments
                  if lo <= pc and pc + 4 <= hi]
        if len(owners) != 1:
            raise ValueError("ambiguous or unmapped instruction")
        lo, pos, size, flags = owners[0]
        if not flags & 1 or pc - lo + 4 > size:
            raise ValueError("instruction is not file-backed executable code")
        return struct.unpack_from("<I", self.image, pos + pc - lo)[0]

    def validate(self, record):
        if not isinstance(record, dict) or set(record) != {"entry", "words", "ir_sha256"}:
            raise ValueError("invalid discovery record")
        entry, words, ir_hash = record["entry"], record["words"], record["ir_sha256"]
        if (not isinstance(ir_hash, str) or not re.fullmatch("[0-9a-f]{64}", ir_hash) or
                not isinstance(words, list) or not 0 < len(words) <= MAX_WORDS):
            raise ValueError("invalid discovery identity")
        self.word(entry)
        previous = -1
        for pair in words:
            if not isinstance(pair, list) or len(pair) != 2:
                raise ValueError("invalid instruction evidence")
            pc, word = pair
            if type(pc) is not int or pc <= previous or type(word) is not int or word != self.word(pc):
                raise ValueError("live executable word differs from ELF")
            previous = pc
        if entry not in {pair[0] for pair in words}:
            raise ValueError("missing entry instruction evidence")
        return entry

    def read(self):
        if self.path.is_symlink():
            raise ValueError("journal symlink refused")
        if not self.path.exists():
            return {}
        if not self.path.is_file() or self.path.stat().st_size > MAX_BYTES:
            raise ValueError("invalid discovery journal size")
        data = json.loads(self.path.read_bytes())
        if (not isinstance(data, dict) or set(data) != {"schema", "identity", "entries"} or
                data["schema"] != SCHEMA or data["identity"] != self.identity or
                not isinstance(data["entries"], list) or len(data["entries"]) > MAX_ENTRIES):
            raise ValueError("discovery journal identity or inventory differs")
        result = {}
        for record in data["entries"]:
            pc = self.validate(record)
            if pc in result:
                raise ValueError("duplicate discovery entry")
            result[pc] = record
        return result

    def record(self, entry, live_words, ir_sha256):
        candidate = {"entry": entry, "words": [list(pair) for pair in live_words],
                     "ir_sha256": ir_sha256}
        self.validate(candidate)
        if entry in self.entries:
            if candidate != self.entries[entry]:
                raise ValueError("conflicting discovery entry")
            return False
        updated = dict(self.entries)
        updated[entry] = candidate
        if len(updated) > MAX_ENTRIES:
            raise ValueError("discovery journal entry budget exceeded")
        payload = stable_json({"schema": SCHEMA, "identity": self.identity,
                               "entries": [updated[pc] for pc in sorted(updated)]}) + b"\n"
        if len(payload) > MAX_BYTES:
            raise ValueError("discovery journal byte budget exceeded")
        self.path.parent.mkdir(parents=True, exist_ok=True)
        if self.read() != self.entries:
            raise ValueError("journal changed during session")
        temporary = None
        try:
            with tempfile.NamedTemporaryFile(dir=self.path.parent, prefix=".jit-discovery-",
                                             delete=False) as stream:
                temporary = Path(stream.name)
                stream.write(payload)
                stream.flush()
                os.fsync(stream.fileno())
            os.replace(temporary, self.path)
            temporary = None
            # Flush the containing directory where supported. On Windows
            # the file is flushed before same-directory atomic replacement.
            if os.name != "nt":
                fd = os.open(self.path.parent, os.O_RDONLY)
                try:
                    os.fsync(fd)
                finally:
                    os.close(fd)
        finally:
            if temporary is not None:
                temporary.unlink(missing_ok=True)
        self.entries = updated
        return True

    def pending(self, covered):
        # Never delete the evidence when promoting. A future cold AOT build
        # can seed the same entries again; a crash cannot lose discoveries.
        return sorted(set(self.entries) - set(covered))
