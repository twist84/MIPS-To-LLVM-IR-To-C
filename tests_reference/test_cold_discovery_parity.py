"""Compare real pinned EE discovery snapshots with synthetic inputs only."""
import argparse
from pathlib import Path
import struct
import tempfile

import reconcile_discovery as rd


def require(condition, message):
    if not condition:
        raise ValueError(message)


def make_elf(path, base, literal):
    # Same stripped two-function ET_EXEC layout as the pinned R5900
    # discovery-cache regression; both functions are naturally reachable.
    image = bytearray(0x200)
    image[:16] = b'\x7fELF\x01\x01\x01' + bytes(9)
    struct.pack_into('<HHIIIIIHHHHHH', image, 16,
                     2, 8, 1, base + 8, 52, 0, 0, 52, 32, 1, 0, 0, 0)
    struct.pack_into('<IIIIIIII', image, 52,
                     1, 0x100, base, base, 0x100, 0x100, 5, 16)
    words = ((0x108, 0x0c000000 | (((base + 0x40) >> 2) & 0x03ffffff)),
             (0x10c, 0), (0x110, 0x03e00008), (0x114, 0),
             (0x140, 0x24020000 | literal), (0x144, 0x03e00008), (0x148, 0))
    for offset, word in words:
        struct.pack_into('<I', image, offset, word)
    path.write_bytes(image)


def produce(recompiler, elf, output, capped):
    args = [elf, output]
    if capped:
        args.append('--max-functions=1')
    rd.run_tool(recompiler, args, 'Synthetic recompiler failed', capture=False)
    cache = output / 'ee_discovery_cache.bin'
    require(cache.is_file() and cache.stat().st_size >= 36, 'Missing snapshot')
    metadata = rd.parse_json(rd.read_limited(output / 'ee_functions.json', rd.MAX_LIST))
    return cache, metadata


def audit_entries(audit, elf, cache):
    report = rd.parse_json(rd.run_tool(audit, (elf, cache), 'Synthetic production audit failed'))
    require(report.get('source') == 'EEIDXC02', 'Wrong audit source')
    return rd.label_map(report.get('entry_sources'), rd.STATIC)


def metadata_entries(metadata):
    entries = metadata['discovered_entries']
    require(isinstance(entries, list), 'Wrong metadata inventory type')
    result = rd.label_map({entry: [] for entry in entries}, rd.STATIC)
    require(len(result) == len(entries) == metadata['functions_discovered'],
            'Metadata inventory count mismatch')
    return set(result)


def expect_audit_refusal(audit, elf, cache):
    try:
        rd.run_tool(audit, (elf, cache), 'Expected refusal')
    except ValueError as error:
        require(str(error) == 'Expected refusal', 'Unexpected audit error')
        return
    raise ValueError('Production audit accepted invalid snapshot')


def run(recompiler, audit, consumer):
    with tempfile.TemporaryDirectory(prefix='ee-cold-parity-') as temporary:
        root = Path(temporary)
        cold_rows, full_rows = {}, {}
        for index, key in enumerate(rd.BUILD_IDS):
            base = 0x00100000 if index < 2 else 0x00200000
            elf = root / f'{key}.elf'
            make_elf(elf, base, index + 7)
            full, full_meta = produce(recompiler, elf, root / f'{key}-full', False)
            capped, cap_meta = produce(recompiler, elf, root / f'{key}-cap', True)
            require(rd.read_limited(full, rd.MAX_LIST) == rd.read_limited(capped, rd.MAX_LIST),
                    'Capped and uncapped snapshots differ')
            expected = {base + 8, base + 0x40}
            require(metadata_entries(full_meta) == metadata_entries(cap_meta) == expected,
                    'Discovery inventory differs')
            require(full_meta['function_count'] == len(full_meta['functions']) == 2
                    and cap_meta['function_count'] == len(cap_meta['functions']) == 1,
                    'Emission cap did not distinguish full and capped output')
            entries = audit_entries(audit, elf, full)
            require(entries == audit_entries(audit, elf, capped)
                    and set(entries) == expected
                    and 'elf_entry' in entries[base + 8]
                    and 'direct_call' in entries[base + 0x40],
                    'Production provenance mismatch')
            full_rows[key] = {'elf': elf, 'cache': full}
            cold_rows[key] = {'elf': elf}
            cap_summary = rd.reconcile({'elf': elf, 'cache': capped}, audit, consumer)
            # These fixtures have no section headers. Production discovers
            # both entries by traversing executable segments; the pinned
            # reference seeds e_entry but scans sections for direct calls,
            # patterns and pointers. The callee is therefore production-only
            # mapped, not a missing or invalid production function.
            expected_counts = {
                'production_entries': 2,
                'reference_records': 1,
                'shared_retained': 1,
                'shared_withheld': 0,
                'shared_conflicting': 0,
                'reference_only_retained': 0,
                'reference_only_withheld': 0,
                'reference_only_conflicting': 0,
                'production_only_mapped': 1,
                'production_only_unmapped': 0,
                'shared_retained_reference_elf_entry': 1,
                'shared_retained_elf_entry': 1,
                'production_only_mapped_direct_call': 1,
            }
            observed_counts = {key: cap_summary[key] for key in expected_counts}
            require(observed_counts == expected_counts,
                    f'Unexpected sectionless reconciliation: {observed_counts}; expected {expected_counts}')
            require(cap_summary == rd.reconcile(full_rows[key], audit, consumer),
                    'Capped and uncapped reconciliation differs')
            print(f'cold_snapshot_fixture={index + 1} passed=1')
        # Real four-build runner, not mocks: creates four new cold snapshots,
        # checks them against the actual audit and compares the entire report.
        full_result = rd.reconcile_four(full_rows, audit, consumer)
        cold_result = rd.reconcile_four(cold_rows, audit, consumer, recompiler)
        require(full_result == cold_result, 'Four-build cold/full results differ')
        first, second = (full_rows[key] for key in rd.BUILD_IDS[:2])
        expect_audit_refusal(audit, second['elf'], first['cache'])
        truncated = root / 'truncated.bin'
        truncated.write_bytes(rd.read_limited(first['cache'], rd.MAX_LIST)[:32])
        expect_audit_refusal(audit, first['elf'], truncated)
    print('cold_snapshot_parity=4 four_build_parity=1 invalid_cache_refusals=2 failures=0')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--recompiler', required=True)
    parser.add_argument('--production-audit', required=True)
    parser.add_argument('--consumer', required=True)
    args = parser.parse_args()
    run([args.recompiler], [args.production_audit], [args.consumer])


if __name__ == '__main__':
    main()
