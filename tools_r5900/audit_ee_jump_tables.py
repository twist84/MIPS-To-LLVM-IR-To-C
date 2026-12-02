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


def match_store_delay_slot(words, pc, read_word, executable):
    """Recognize the absolute-table shape when its branch slot is an SW."""
    if len(words) != 10 or words[2] >> 26 != 43:
        return None
    normalized = list(words)
    normalized[2] = 0
    site = match(normalized, pc, read_word, executable)
    if site is None:
        return None
    site['fallthrough'] = pc + 12
    site['delay_slot_store'] = words[2]
    return site


def match_indexed_offset(words, pc, read_word, executable):
    # sltiu; beq; scaled-index delay slot; lui; addu; offset lw; jr; nop.
    guard, branch, slot, hi, add, load, jump, delay = words
    index = (guard >> 21) & 31
    predicate = (guard >> 16) & 31
    count = guard & 0xffff
    scaled = (slot >> 11) & 31
    base = (hi >> 16) & 31
    target = (load >> 16) & 31
    add_rs = (add >> 21) & 31
    add_rt = (add >> 16) & 31
    if (guard >> 26 != 11 or not 1 <= count <= 256 or
            not index or not predicate or not scaled or not base or not target or
            branch >> 26 != 4 or (branch >> 21) & 31 != predicate or
            (branch >> 16) & 31 != 0 or
            slot != (index << 16 | scaled << 11 | 2 << 6) or
            hi >> 26 != 15 or (hi >> 21) & 31 or base == scaled or
            add >> 26 or add & 0x7c0 or add & 63 != 0x21 or
            (add >> 11) & 31 != base or
            (add_rs, add_rt) not in ((base, scaled), (scaled, base)) or
            load >> 26 != 35 or (load >> 21) & 31 != base or
            jump != (target << 21 | 8) or delay != 0):
        return None
    default = pc + 8 + 4 * sign16(branch)
    table = ((hi & 0xffff) << 16) + sign16(load)
    if (table < 0 or table + 4 * count > 2**32 or table & 3 or
            not executable(default)):
        return None
    targets = [read_word(table + 4 * i) for i in range(count)]
    if any(t is None or t & 3 or not executable(t) for t in targets):
        return None
    return {"guard": pc, "dispatch": pc + 24, "default": default,
            "table": table, "targets": targets}


def post_delay_indexed_offset(words, pc, read_word, executable):
    # sltiu; beq/beql predicate,zero,default; delay slot; sll; lui;
    # addu; lw target,offset(base); jr; nop. The bound is explicit.
    guard, branch, slot, shift, hi, add, load, jump, delay = words
    index = (guard >> 21) & 31
    predicate = (guard >> 16) & 31
    count = guard & 0xffff
    scaled = (shift >> 11) & 31
    base = (hi >> 16) & 31
    target = (load >> 16) & 31
    opcode = branch >> 26
    if (guard >> 26 != 11 or not 1 <= count <= 256 or
            not index or not predicate or index == predicate or
            opcode not in (4, 20) or
            (branch >> 21) & 31 != predicate or
            (branch >> 16) & 31 != 0 or
            not _delay_slot_preserves_index(slot, index) or
            shift != (index << 16 | scaled << 11 | 2 << 6) or
            not scaled or not base or base in (index, scaled) or
            hi >> 26 != 15 or (hi >> 21) & 31 or
            add >> 26 or add & 0x7c0 or add & 63 != 0x21 or
            (add >> 11) & 31 != base or
            ((add >> 21) & 31, (add >> 16) & 31) not in
                ((base, scaled), (scaled, base)) or
            load >> 26 != 35 or (load >> 21) & 31 != base or
            not target or
            jump != (target << 21 | 8) or delay != 0):
        return None
    default = pc + 8 + 4 * sign16(branch)
    table = ((hi & 0xffff) << 16) + sign16(load)
    if (table < 0 or table + 4 * count > 2**32 or table & 3 or
            not executable(default)):
        return None
    targets = [read_word(table + 4 * i) for i in range(count)]
    if any(t is None or t & 3 or not executable(t) for t in targets):
        return None
    return {'guard': pc, 'fallthrough': pc + 12, 'dispatch': pc + 28,
            'default': default, 'table': table, 'targets': targets}


def _delay_slot_control(word):
    opcode = word >> 26
    if opcode in (1, 2, 3, 4, 5, 6, 7, 20, 21, 22, 23):
        return True
    if opcode in (16, 17, 18) and ((word >> 21) & 31) == 8:
        return True
    return opcode == 0 and (word & 63) in (8, 9)


def _delay_slot_preserves_index(word, index):
    """Match the conservative safe-slot contract used by the C++ pilot."""
    if word == 0:
        return True
    opcode = word >> 26
    if opcode == 1 or 2 <= opcode <= 7 or 20 <= opcode <= 23:
        return False
    if opcode == 0:
        funct = word & 63
        if funct in (0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x0a, 0x0b,
                     0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
                     0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f):
            return ((word >> 11) & 31) != index
        return False
    if 8 <= opcode <= 15 or 32 <= opcode <= 38 or 48 <= opcode <= 55:
        return ((word >> 16) & 31) != index
    if 40 <= opcode <= 47:
        return True
    if opcode in (16, 17, 18):
        cop_rs = (word >> 21) & 31
        if cop_rs == 8:
            return False
        if cop_rs in (0, 2):
            return ((word >> 16) & 31) != index
        return True
    return False


def _writes_gpr(word):
    opcode = word >> 26
    if opcode == 0:
        return (word >> 11) & 31
    if opcode == 3:
        return 31
    if opcode in (4, 5, 6, 7, 20, 21, 22, 23):
        return None
    if opcode == 1:
        return 31 if ((word >> 16) & 31) in (16, 17, 18, 19) else None
    if opcode in (8, 9, 10, 11, 12, 13, 14, 15,
                  32, 33, 34, 35, 36, 37, 38,
                  48, 49, 50, 51, 52, 53, 54, 55):
        return (word >> 16) & 31
    if opcode in (16, 17, 18):
        return (word >> 16) & 31 if ((word >> 21) & 31) in (0, 2) else None
    if word == 0:
        return 0
    return -1


def instruction_owner_metrics(metadata):
    """Summarize exact per-function instruction-PC ownership when emitted."""
    functions = metadata.get('functions', [])
    owners = {}
    missing = 0
    invalid = 0
    duplicate_entries = 0
    count_mismatches = 0
    owner_samples = []

    for function in functions:
        raw_pcs = function.get('owned_instruction_pcs')
        if not isinstance(raw_pcs, list):
            missing += 1
            continue
        entry = int(function['vaddr'], 0)
        pcs = set()
        for value in raw_pcs:
            try:
                pc = int(value, 0) if isinstance(value, str) else int(value)
            except (TypeError, ValueError):
                invalid += 1
                continue
            if pc < 0 or pc > 0xffffffff or pc & 3:
                invalid += 1
                continue
            if pc in pcs:
                duplicate_entries += 1
            pcs.add(pc)
            owners.setdefault(pc, set()).add(entry)
        reported = function.get('insn_count')
        if reported is not None and len(pcs) != reported:
            count_mismatches += 1

    overlaps = [(pc, sorted(entries)) for pc, entries in owners.items()
                if len(entries) > 1]
    for pc, entries in sorted(overlaps)[:25]:
        owner_samples.append({'pc': hex(pc), 'functions': [hex(entry) for entry in entries]})
    histogram = {}
    for entries in owners.values():
        count = len(entries)
        histogram[count] = histogram.get(count, 0) + 1

    return {
        'available': missing == 0 and invalid == 0,
        'function_count': len(functions),
        'functions_with_instruction_pcs': len(functions) - missing,
        'functions_missing_instruction_pcs': missing,
        'invalid_instruction_pc_entries': invalid,
        'duplicate_entries_within_function': duplicate_entries,
        'functions_with_insn_count_mismatch': count_mismatches,
        'unique_instruction_pcs': len(owners),
        'instruction_owner_assignments': sum(len(entries) for entries in owners.values()),
        'instruction_pcs_with_multiple_function_owners': len(overlaps),
        'duplicate_instruction_owner_assignments': sum(
            len(entries) - 1 for _, entries in overlaps),
        'maximum_functions_per_instruction_pc': max(histogram, default=0),
        'owner_count_histogram': {str(k): v for k, v in sorted(histogram.items())},
        'multiple_owner_sample': owner_samples,
    }


def pc_owner_map(metadata, field):
    """Map a block or instruction PC to its exact function-entry owners."""
    owners = {}
    for function in metadata.get('functions', []):
        values = function.get(field, [])
        if not isinstance(values, list):
            continue
        entry = int(function['vaddr'], 0)
        for value in values:
            try:
                pc = int(value, 0) if isinstance(value, str) else int(value)
            except (TypeError, ValueError):
                continue
            if 0 <= pc <= 0xffffffff and not pc & 3:
                owners.setdefault(pc, set()).add(entry)
    return owners


def baseline_anchor_known(fallthrough, dispatch, block_owners,
                         instruction_owners):
    """Match the pilot contract: fallthrough block plus owned JR instruction."""
    return (fallthrough in block_owners and dispatch in instruction_owners)


def target_ownership_metrics(targets, baseline_blocks, production_blocks,
                             baseline_instructions, production_instructions):
    """Classify candidate targets by exact block and instruction ownership."""
    targets = set(targets)
    baseline_block_targets = targets & baseline_blocks.keys()
    production_block_targets = targets & production_blocks.keys()
    baseline_instruction_targets = targets & baseline_instructions.keys()
    production_instruction_targets = targets & production_instructions.keys()
    interior_instruction_targets = (
        production_instruction_targets - production_block_targets)
    unowned_instruction_targets = targets - production_instruction_targets
    return {
        'unique_target_count': len(targets),
        'baseline_block_target_count': len(baseline_block_targets),
        'production_block_target_count': len(production_block_targets),
        'baseline_instruction_target_count': len(baseline_instruction_targets),
        'production_instruction_target_count': len(production_instruction_targets),
        'production_instruction_targets_without_block_start': len(
            interior_instruction_targets),
        'production_targets_without_instruction_owner': len(
            unowned_instruction_targets),
        'production_targets_without_instruction_owner_sample': [
            hex(pc) for pc in sorted(unowned_instruction_targets)[:25]],
        'production_instruction_targets_without_block_start_sample': [
            hex(pc) for pc in sorted(interior_instruction_targets)[:25]],
    }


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
    cold_block_owners = pc_owner_map(cold, 'block_pcs')
    production_block_owners = pc_owner_map(production, 'block_pcs')
    cold_instruction_owners = pc_owner_map(cold, 'owned_instruction_pcs')
    production_instruction_owners = pc_owner_map(
        production, 'owned_instruction_pcs')
    cold_instruction_ownership = instruction_owner_metrics(cold)
    production_instruction_ownership = instruction_owner_metrics(production)
    sites = []
    indexed_offset_sites = []
    store_delay_sites = []
    post_delay_sites = []
    for start, end, off, flags in segments:
        if not flags & 1 or start & 3:
            continue
        raw = tuple(w[0] for w in struct.iter_unpack('<I', data[off:off + ((end-start)//4)*4]))
        for i in range(len(raw) - 9):
            if raw[i] >> 26 != 11:
                continue
            site = match(raw[i:i+10], start + 4*i, read_word, executable)
            if site:
                site['baseline_anchor_known'] = baseline_anchor_known(
                    site['guard'] + 12, site['dispatch'], cold_block_owners,
                    cold_instruction_owners)
                site['table_writable'] = any(mapping(site['table'] + 4*j)[3] & 2
                                             for j in range(len(site['targets'])))
                sites.append(site)
            indexed_site = match_indexed_offset(
                raw[i:i+8], start + 4*i, read_word, executable)
            if indexed_site:
                indexed_site['baseline_anchor_known'] = baseline_anchor_known(
                    indexed_site['guard'] + 12, indexed_site['dispatch'],
                    cold_block_owners, cold_instruction_owners)
                indexed_site['table_writable'] = any(
                    mapping(indexed_site['table'] + 4*j)[3] & 2
                    for j in range(len(indexed_site['targets'])))
                indexed_offset_sites.append(indexed_site)
    for start, end, off, flags in segments:
        if not flags & 1 or start & 3:
            continue
        raw = tuple(w[0] for w in struct.iter_unpack(
            '<I', data[off:off + ((end-start)//4)*4]))
        for i in range(len(raw) - 9):
            if raw[i] >> 26 != 11:
                continue
            store_site = match_store_delay_slot(
                raw[i:i+10], start + 4*i, read_word, executable)
            if store_site:
                store_site['baseline_anchor_known'] = baseline_anchor_known(
                    store_site['fallthrough'], store_site['dispatch'],
                    cold_block_owners, cold_instruction_owners)
                store_site['table_writable'] = any(
                    mapping(store_site['table'] + 4*j)[3] & 2
                    for j in range(len(store_site['targets'])))
                store_delay_sites.append(store_site)
    for start, end, off, flags in segments:
        if not flags & 1 or start & 3:
            continue
        raw = tuple(w[0] for w in struct.iter_unpack(
            '<I', data[off:off + ((end-start)//4)*4]))
        for i in range(len(raw) - 8):
            if raw[i] >> 26 != 11:
                continue
            site = post_delay_indexed_offset(
                raw[i:i+9], start + 4*i, read_word, executable)
            if site:
                site['baseline_anchor_known'] = baseline_anchor_known(
                    site['fallthrough'], site['dispatch'], cold_block_owners,
                    cold_instruction_owners)
                site['table_writable'] = any(
                    mapping(site['table'] + 4*j)[3] & 2
                    for j in range(len(site['targets'])))
                post_delay_sites.append(site)

    candidates = {t for s in sites for t in s['targets']}
    anchored = {t for s in sites if s['baseline_anchor_known'] for t in s['targets']}
    indexed_candidates = {t for s in indexed_offset_sites for t in s['targets']}
    post_delay_candidates = {t for s in post_delay_sites for t in s['targets']}
    store_delay_candidates = {
        t for s in store_delay_sites for t in s['targets']}
    post_delay_anchored = {
        t for s in post_delay_sites if s['baseline_anchor_known'] for t in s['targets']}
    store_delay_anchored = {
        t for s in store_delay_sites if s['baseline_anchor_known'] for t in s['targets']}
    indexed_anchored = {
        t for s in indexed_offset_sites if s['baseline_anchor_known'] for t in s['targets']}
    combined_anchored = anchored | indexed_anchored
    target_ownership = {
        'absolute': target_ownership_metrics(
            candidates, cold_block_owners, production_block_owners,
            cold_instruction_owners, production_instruction_owners),
        'indexed_offset': target_ownership_metrics(
            indexed_candidates, cold_block_owners, production_block_owners,
            cold_instruction_owners, production_instruction_owners),
        'post_delay_indexed_offset': target_ownership_metrics(
            post_delay_candidates, cold_block_owners, production_block_owners,
            cold_instruction_owners, production_instruction_owners),
        'store_delay_slot_absolute': target_ownership_metrics(
            store_delay_candidates, cold_block_owners, production_block_owners,
            cold_instruction_owners, production_instruction_owners),
    }
    return {'schema': 'ee-bounded-jump-table-audit-v2', 'sites': sites,
            'indexed_offset_sites': indexed_offset_sites,
            'post_delay_indexed_offset_sites': post_delay_sites,
            'store_delay_slot_sites': store_delay_sites,
            'store_delay_slot_site_count': len(store_delay_sites),
            'store_delay_slot_anchored_site_count': sum(
                site['baseline_anchor_known'] for site in store_delay_sites),
            'store_delay_slot_unique_targets': len(store_delay_candidates),
            'store_delay_slot_anchored_targets': len(store_delay_anchored),
            'store_delay_slot_missing_baseline_entries': sorted(
                store_delay_candidates & (pe-ce)),
            'store_delay_slot_missing_baseline_blocks': sorted(
                store_delay_candidates & (pb-cb)),
            'post_delay_indexed_offset_site_count': len(post_delay_sites),
            'post_delay_indexed_offset_anchored_site_count': sum(
                s['baseline_anchor_known'] for s in post_delay_sites),
            'post_delay_indexed_offset_unique_targets': len(post_delay_candidates),
            'post_delay_indexed_offset_anchored_targets': len(post_delay_anchored),
            'post_delay_indexed_offset_missing_gameplay_entries': sorted(
                post_delay_candidates & (pe-ce)),
            'post_delay_indexed_offset_missing_gameplay_blocks': sorted(
                post_delay_candidates & (pb-cb)),
            'indexed_offset_site_count': len(indexed_offset_sites),
            'indexed_offset_anchored_site_count': sum(
                s['baseline_anchor_known'] for s in indexed_offset_sites),
            'indexed_offset_unique_targets': len(indexed_candidates),
            'indexed_offset_anchored_targets': len(indexed_anchored),
            'indexed_offset_anchored_missing_gameplay_entries': sorted(
                indexed_anchored & (pe-ce)),
            'indexed_offset_anchored_missing_gameplay_blocks': sorted(
                indexed_anchored & (pb-cb)),
            'combined_anchored_missing_gameplay_entries': sorted(
                combined_anchored & (pe-ce)),
            'combined_anchored_missing_gameplay_blocks': sorted(
                combined_anchored & (pb-cb)),
            'combined_anchored_new_blocks': sorted(combined_anchored-cb),
            'site_count': len(sites), 'anchored_sites': sum(s['baseline_anchor_known'] for s in sites),
            'unique_targets': len(candidates), 'anchored_targets': len(anchored),
            'missing_gameplay_entries': len(pe-ce), 'missing_gameplay_blocks': len(pb-cb),
            'anchored_missing_gameplay_entries': sorted(anchored & (pe-ce)),
            'anchored_missing_gameplay_blocks': sorted(anchored & (pb-cb)),
            'anchored_new_blocks': sorted(anchored-cb),
            'instruction_ownership': {
                'cold': cold_instruction_ownership,
                'production': production_instruction_ownership},
            'target_ownership': target_ownership,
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

