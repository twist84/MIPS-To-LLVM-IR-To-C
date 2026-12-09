"""Read-only residual review using the actual production cache-validating audit."""
import argparse
import json
from pathlib import Path
import re
import sys
import tempfile

import reconcile_discovery as rd

KEYS = ('targets', 'site_observations', 'site_decoded_same_word', 'site_decoded_different_word',
        'site_absent_adjacent', 'site_absent_isolated', 'target_decoded', 'target_not_decoded',
        'target_has_decoded_source', 'target_no_decoded_source')


def parse_counts(data, keys):
    counts = {}
    for line in data.decode('ascii').splitlines():
        match = re.fullmatch(r'([a-z_]+)=([0-9]{1,7})', line)
        if not match or match[1] not in keys or match[1] in counts or int(match[2]) > 4_000_000:
            raise ValueError('Invalid call review field')
        counts[match[1]] = int(match[2])
    if 'targets' not in counts:
        raise ValueError('Missing call review total')
    return counts


def read_counts(data):
    counts = parse_counts(data, KEYS)
    result = {key: counts.get(key, 0) for key in KEYS}
    if (result['site_observations'] != sum(result[key] for key in KEYS[2:6])
            or result['targets'] != result['target_decoded'] + result['target_not_decoded']
            or result['targets'] != result['target_has_decoded_source'] + result['target_no_decoded_source']
            or result['targets'] > result['site_observations']
            or result['target_has_decoded_source'] > result['site_decoded_same_word'] + result['site_decoded_different_word']):
        raise ValueError('Call review partition mismatch')
    return result


GROUPS = tuple(f'{mask}_{pointer}' for mask in
               ('frame', 'leaf', 'tail', 'frame_leaf', 'frame_tail', 'leaf_tail', 'frame_leaf_tail')
               for pointer in ('plain', 'pointer'))
MEMBERSHIPS = ('decoded_adjacent', 'decoded_isolated', 'absent_adjacent', 'absent_isolated')
FLOWS = ('return_candidate', 'incomplete_flow', 'node_limit', 'unresolved_transfer', 'no_return')
MEMBERSHIP_KEYS = ('targets',) + tuple(
    key for group in GROUPS for key in (f'{group}_total', *(
        f'{group}_{membership}_{flow}' for membership in MEMBERSHIPS for flow in FLOWS)))


POINTER_GROUPS = tuple(f'{mixed}_{array}_{family}'
                       for mixed in ('mixed', 'not_mixed')
                       for array in ('array', 'no_array')
                       for family in ('family', 'no_family'))
POINTER_FLOWS = (*FLOWS, 'not_examined')
POINTER_KEYS = ('targets',) + tuple(
    key for group in POINTER_GROUPS for key in (f'{group}_total', *(
        f'{group}_{membership}_{flow}' for membership in MEMBERSHIPS for flow in POINTER_FLOWS)))


def read_partition(data, keys, groups, flows):
    counts = parse_counts(data, keys)
    if counts['targets'] != sum(counts.get(f'{group}_total', 0) for group in groups):
        raise ValueError('Residual membership total mismatch')
    for group in groups:
        if counts.get(f'{group}_total', 0) != sum(
                counts.get(f'{group}_{membership}_{flow}', 0)
                for membership in MEMBERSHIPS for flow in flows):
            raise ValueError('Residual membership partition mismatch')
    return counts


def read_membership_counts(data):
    return read_partition(data, MEMBERSHIP_KEYS, GROUPS, FLOWS)


def read_pointer_counts(data):
    return read_partition(data, POINTER_KEYS, POINTER_GROUPS, POINTER_FLOWS)


PRODUCTION_GROUPS = tuple(f'{provenance}_{source}'
                          for provenance in ('address_taken', 'other')
                          for source in ('none', 'word', 'addiu', 'word_addiu', 'ori',
                                         'word_ori', 'addiu_ori', 'word_addiu_ori'))
PRODUCTION_KEYS = ('targets',) + tuple(
    f'{group}_{suffix}' for group in PRODUCTION_GROUPS for suffix in ('total', 'decoded', 'absent'))


def read_production_counts(data):
    counts = parse_counts(data, PRODUCTION_KEYS)
    if counts['targets'] != sum(counts.get(f'{group}_total', 0) for group in PRODUCTION_GROUPS):
        raise ValueError('Production residual total mismatch')
    for group in PRODUCTION_GROUPS:
        if counts.get(f'{group}_total', 0) != (counts.get(f'{group}_decoded', 0)
                                               + counts.get(f'{group}_absent', 0)):
            raise ValueError('Production residual partition mismatch')
    return counts


def review(elf, cache, audit, reviewer, *, membership=False, pointer_membership=False,
           production_membership=False):
    if sum((membership, pointer_membership, production_membership)) > 1:
        raise ValueError('Conflicting review modes')
    row = {'elf': elf, 'cache': cache}
    before = rd.identities(row)
    fingerprint = rd.read_cache_fingerprint(cache)
    report = rd.parse_json(rd.run_tool(audit, (elf, cache), 'Production audit failed'))
    if report.get('source') != 'EEIDXC02':
        raise ValueError('Unexpected production audit source')
    inventory = rd.label_map(report.get('entry_sources'), rd.STATIC)
    rd.require_unchanged(row, before)
    with tempfile.TemporaryDirectory(prefix='ee-call-review-') as directory:
        export = Path(directory) / 'provenance.tsv'
        data = (f'EEIDXC02\t{fingerprint:016x}\n' + ''.join(
            f'0x{pc:08x}\t{",".join(sorted(labels)) or "-"}\n'
            for pc, labels in sorted(inventory.items()))).encode('ascii')
        if len(data) > rd.MAX_LIST:
            raise ValueError('Provenance export exceeds limit')
        export.write_bytes(data)
        arguments = (elf, cache, export)
        parser = read_counts
        if membership:
            arguments += ('--residual-membership',)
            parser = read_membership_counts
        elif pointer_membership:
            arguments += ('--pointer-membership',)
            parser = read_pointer_counts
        elif production_membership:
            arguments += ('--production-membership',)
            parser = read_production_counts
        counts = parser(rd.run_tool(reviewer, arguments, 'Residual review failed'))
    rd.require_unchanged(row, before)
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--elf', type=Path, required=True)
    parser.add_argument('--cache', type=Path, required=True)
    parser.add_argument('--production-audit', required=True)
    parser.add_argument('--reviewer', required=True)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--residual-membership', action='store_true')
    modes.add_argument('--pointer-membership', action='store_true')
    modes.add_argument('--production-membership', action='store_true')
    args = parser.parse_args()
    try:
        counts = review(args.elf, args.cache, [args.production_audit], [args.reviewer],
                        membership=args.residual_membership, pointer_membership=args.pointer_membership,
                        production_membership=args.production_membership)
    except (OSError, ValueError, RecursionError):
        print('Residual review failed', file=sys.stderr)
        return 1
    print(json.dumps(counts, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
