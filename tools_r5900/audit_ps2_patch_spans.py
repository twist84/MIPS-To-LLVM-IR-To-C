#!/usr/bin/env python3
"""Classify selected PNACH byte spans against verified original native ownership.

This is read-only evidence, not authority to execute unowned guest RAM as data.
"""
import argparse
from dataclasses import asdict
import json
import hashlib
from pathlib import Path
import sys

from r5900_layout import RUNTIME_DIR, WORKSPACE_DIR, game_identity
import run_game
import shared_ee_ir as ir
from refresh_ps2_patch_ir import digest_json, exact_owners

sys.path.insert(0, str(WORKSPACE_DIR))
from common.elf_patch_projection import analyze_projection, load_segments
from common.ps2_patches import EE_RAM_SIZE, PatchWrite, discover_pnach, parse_pnach, select_groups


def touched_words(write):
    if (write.width not in (1, 2, 4) or not 0 <= write.address <= EE_RAM_SIZE - write.width or
            not 0 <= write.value < 1 << (8 * write.width)):
        raise ValueError('invalid typed RAM span')
    return list(range(write.address & ~3, ((write.address + write.width - 1) & ~3) + 4, 4))


def classify(data, writes, metadata):
    """Separate known code from unowned file-backed executable and RAM candidates."""
    segments, protected = load_segments(data)
    addresses = sorted({f'0x{pc:08X}' for write in writes for pc in touched_words(write)})
    owners = exact_owners(metadata, addresses)
    result = []
    for write in writes:
        start, end = write.address, write.address + write.width
        pcs = [f'0x{pc:08X}' for pc in touched_words(write)]
        row = {**asdict(write), 'instruction_owners': {pc: owners[pc] for pc in pcs}}
        has_owner = any(owners[pc] for pc in pcs)
        matches = [s for s in segments if start < s.address + s.memsz and end > s.address]
        kind = 'mixed_or_ambiguous'
        if not matches:
            kind = 'owned_outside_elf_review' if has_owner else 'unmapped_ram_candidate'
        elif len(matches) == 1:
            s = matches[0]
            row.update(segment=s.index, segment_executable=bool(s.flags & 1))
            if s.address <= start and end <= s.address + s.memsz:
                if start >= s.address + s.filesz:
                    kind = 'owned_bss_review' if has_owner else 'bss_candidate'
                elif end <= s.address + s.filesz:
                    offset = s.offset + start - s.address
                    if (any(offset < stop and offset + write.width > first for first, stop in protected) or
                            any(other.index != s.index and other.filesz and
                                offset < other.offset + other.filesz and offset + write.width > other.offset
                                for other in segments)):
                        kind = 'protected_or_aliased_file_review'
                    elif s.flags & 1:
                        # A writable/executable segment may contain constants, jump tables or code caves.
                        # Lack of original ownership never proves data-only status.
                        aligned = analyze_projection(data, [PatchWrite(write.timing, pc, 0, write.line)
                                                            for pc in touched_words(write)])
                        if any(r['status'] != 'file_backed' or not r.get('executable') for r in aligned):
                            kind = 'mixed_or_ambiguous'
                        else:
                            kind = 'owned_executable' if has_owner else 'unowned_executable_review'
                    else:
                        kind = 'owned_nonexec_review' if has_owner else 'nonexec_file_candidate'
        row['classification'] = kind
        row['runtime_data_candidate'] = kind in ('bss_candidate', 'unmapped_ram_candidate', 'nonexec_file_candidate')
        result.append(row)
    return result


def data_plan_bytes(rows):
    """Only explicit timing-1 BSS/unmapped writes; all file-backed regions stay guarded."""
    if not 0 < len(rows) <= 4096:
        raise ValueError('invalid RAM-only patch count')
    seen, lines = set(), []
    for row in rows:
        address, width, value = (row[key] for key in ('address', 'width', 'value'))
        if (row['timing'] != 1 or row['classification'] not in ('bss_candidate', 'unmapped_ram_candidate') or
                any(row['instruction_owners'].values()) or width not in (1, 2, 4) or
                not 0 <= address <= EE_RAM_SIZE - width or not 0 <= value < 1 << (8 * width)):
            raise ValueError(f'unsafe RAM-only patch at 0x{address:08X}')
        span = set(range(address, address + width))
        if seen & span:
            raise ValueError('overlapping RAM-only patch')
        seen.update(span)
        lines.append(f'{address:08x} {width} {value:08x}')
    return ('ps2-data-vsync-v1\n' + str(len(lines)) + '\n' + '\n'.join(lines) + '\n').encode('ascii')


def original_inventory(generation, identity):
    marker = generation / 'matched-comparison.json'
    report = ir.read_json(marker)
    inputs = report['inputs']
    arm = report['arms']['original']
    directory = generation / 'original' / 'ir'
    metadata_path = directory / 'ee_functions.json'
    metadata = ir.read_json(metadata_path)
    if (report['schema'] != 'ps2-matched-patch-ir-v1' or report['complete'] is not True or
            report['runtime_executed'] is not False or report['key'] != digest_json(inputs) or
            generation.name != 'matched-' + report['key'][:24] or inputs['projection']['original_elf'] != identity or
            metadata_path.resolve(strict=True) != metadata_path or ir.digest(metadata_path) != arm['metadata_sha256'] or
            len(metadata['functions']) != metadata['function_count'] or metadata['function_count'] != arm['modules'] or
            run_game.hash_ir_modules(directory, metadata['functions'], require_owned_directory=True) != arm['ir_sha256'] or
            arm['coverage']['missing_dispatch_entries'] or arm['coverage']['missing_production_block_pcs']):
        raise ValueError('original matched ownership inventory mismatch')
    return metadata, {'generation': report['key'], 'metadata_sha256': arm['metadata_sha256'],
                      'comparison_sha256': ir.digest(marker)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    parser.add_argument('--patch-dir', type=Path, default=RUNTIME_DIR / 'patches')
    parser.add_argument('--generation', required=True, type=Path)
    parser.add_argument('--group', action='append', default=[])
    parser.add_argument('--data-plan', type=Path, help='Write a fresh bounded RAM-only timing-1 pilot plan; requires explicit groups')
    args = parser.parse_args()
    try:
        elf = args.elf.resolve(strict=True)
        _, identity = game_identity(elf)
        data = elf.read_bytes()
        path = discover_pnach(args.patch_dir, identity['crc'])
        if path is None:
            raise ValueError('no CRC-matched PNACH')
        raw = path.read_bytes()
        patch = parse_pnach(raw)
        if args.data_plan is not None and not args.group:
            raise ValueError('--data-plan requires explicit --group selection')
        groups = args.group or [group.name for group in patch.groups if group.writes]
        writes = select_groups(patch, groups)
        metadata, reference = original_inventory(args.generation.resolve(strict=True), identity)
        rows = classify(data, writes, metadata)
        group_by_line = {write.line: group.name for group in patch.groups for write in group.writes}
        for row in rows:
            row['group'] = group_by_line[row['line']]
        if elf.read_bytes() != data or path.read_bytes() != raw or game_identity(elf)[1] != identity:
            raise ValueError('patch span inputs changed')
        plan_info = {}
        if args.data_plan is not None:
            plan = data_plan_bytes(rows)
            output = args.data_plan.absolute()
            # Exclusive creation preserves all existing publications and inputs.
            with output.open('xb') as stream:
                stream.write(plan)
            plan_info = {'data_plan': str(output), 'data_plan_sha256': hashlib.sha256(plan).hexdigest()}
        print(json.dumps({'schema': 'ps2-patch-span-audit-v1', 'original_elf': identity,
                          'patch_sha256': patch.sha256, 'ownership': reference, 'groups': groups,
                          'writes': rows, **plan_info, 'runtime_launch_allowed': False}, indent=2))
        return 0
    except (OSError, ValueError, KeyError, TypeError, RuntimeError) as error:
        parser.exit(1, f'Patch span audit refused: {error}\n')


if __name__ == '__main__':
    raise SystemExit(main())
