#!/usr/bin/env python3
"""Read-only audit of one bounded R5900 absolute jump-table idiom."""
import argparse
import json
import struct
from pathlib import Path


def sign16(word):
    return (word & 0xffff) - (0x10000 if word & 0x8000 else 0)


def match(words, pc, read_word, executable):
    # sltiu; beq predicate,zero,default; slot; lui; sll; addiu;
    # addu; lw; jr; nop. Exact register dependencies, not just opcodes.
    a, b, slot, hi, shift, lo, add, load, jump, delay = words
    index = (a >> 21) & 31
    predicate = (a >> 16) & 31
    count = a & 0xffff
    base = (hi >> 16) & 31
    if (a >> 26 != 11 or not 1 <= count <= 256 or
            not index or not predicate or not base or
            len({index, predicate, base}) != 3 or
            b >> 16 != (4 << 10 | predicate << 5) or
            hi >> 21 != 15 << 5 or
            shift != (index << 16 | index << 11 | 2 << 6) or
            lo >> 16 != (9 << 10 | base << 5 | base) or
            add not in ((base << 21 | index << 16 | index << 11 | 0x21),
                        (index << 21 | base << 16 | index << 11 | 0x21)) or
            load != (35 << 26 | index << 21 | index << 16) or
            jump != (index << 21 | 8) or delay != 0):
        return None
    # Permit NOP or an OR/DADDU/ADDU move to an unrelated register.
    if slot:
        rd = (slot >> 11) & 31
        if (slot >> 26 or slot & 0x7c0 or slot & 63 not in (0x21, 0x25, 0x2d)
                or not rd or rd in (index, predicate, base)
                or ((slot >> 21) & 31 and (slot >> 16) & 31)):
            return None
    default = pc + 8 + 4 * sign16(b)
    table = ((hi & 0xffff) << 16) + sign16(lo)
    if table < 0 or table + 4 * count > 2**32 or table & 3 or not executable(default):
        return None
    targets = [read_word(table + 4 * i) for i in range(count)]
    if any(t is None or t & 3 or not executable(t) for t in targets):
        return None
    return {"guard": pc, "dispatch": pc + 32, "default": default,
            "table": table, "targets": targets}


def audit(data, cold, production):
    if data[:7] != b'\x7fELF\x01\x01\x01' or len(data) < 52:
        raise ValueError('expected ELF32 little-endian')
    kind, machine = struct.unpack_from('<HH', data, 16)
    phoff = struct.unpack_from('<I', data, 28)[0]
    entsize, count = struct.unpack_from('<HH', data, 42)
    if kind != 2 or machine != 8 or entsize != 32 or phoff + count * 32 > len(data):
        raise ValueError('unsupported ELF header')
    segments = []
    for i in range(count):
        t, off, addr, _, size, mem, flags, _ = struct.unpack_from('<8I', data, phoff + i * 32)
        if t != 1:
            continue
        if size > mem or off + size > len(data) or addr + mem > 2**32:
            raise ValueError('invalid load segment')
        if size:
            segments.append((addr, addr + size, off, flags))

    def mapping(addr):
        hits = [s for s in segments if s[0] <= addr and addr + 4 <= s[1]]
        return hits[0] if len(hits) == 1 else None

    def read_word(addr):
        s = mapping(addr)
        return struct.unpack_from('<I', data, s[2] + addr - s[0])[0] if s else None

    def executable(addr):
        s = mapping(addr)
        return bool(s and s[3] & 1 and not addr & 3)

    def inventory(meta):
        return ({int(f['vaddr'], 0) for f in meta['functions']},
                {int(pc, 0) for f in meta['functions'] for pc in f['block_pcs']})

    ce, cb = inventory(cold)
    pe, pb = inventory(production)
    sites = []
    for start, end, off, flags in segments:
        if not flags & 1 or start & 3:
            continue
        raw = tuple(w[0] for w in struct.iter_unpack('<I', data[off:off + ((end-start)//4)*4]))
        for i in range(len(raw) - 9):
            if raw[i] >> 26 != 11:
                continue
            site = match(raw[i:i+10], start + 4*i, read_word, executable)
            if site:
                site['dispatch_block_known'] = site['guard'] + 12 in cb
                site['table_writable'] = any(mapping(site['table'] + 4*j)[3] & 2
                                             for j in range(len(site['targets'])))
                sites.append(site)
    candidates = {t for s in sites for t in s['targets']}
    anchored = {t for s in sites if s['dispatch_block_known'] for t in s['targets']}
    return {'schema': 'ee-bounded-jump-table-audit-v1', 'sites': sites,
            'site_count': len(sites), 'anchored_sites': sum(s['dispatch_block_known'] for s in sites),
            'unique_targets': len(candidates), 'anchored_targets': len(anchored),
            'missing_gameplay_entries': len(pe-ce), 'missing_gameplay_blocks': len(pb-cb),
            'anchored_missing_gameplay_entries': sorted(anchored & (pe-ce)),
            'anchored_missing_gameplay_blocks': sorted(anchored & (pb-cb)),
            'anchored_new_blocks': sorted(anchored-cb),
            'runtime_executed': False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    parser.add_argument('cold', type=Path)
    parser.add_argument('production', type=Path)
    args = parser.parse_args()
    print(json.dumps(audit(args.elf.read_bytes(), json.loads(args.cold.read_bytes()),
                           json.loads(args.production.read_bytes())), indent=2))


if __name__ == '__main__':
    main()
