"""Read-only local caller review using the actual production cache-validating audit."""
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


def read_counts(data):
    counts = {}
    for line in data.decode('ascii').splitlines():
        match = re.fullmatch(r'([a-z_]+)=([0-9]{1,7})', line)
        if not match or match[1] not in KEYS or match[1] in counts or int(match[2]) > 4_000_000:
            raise ValueError('Invalid call review field')
        counts[match[1]] = int(match[2])
    if 'targets' not in counts:
        raise ValueError('Missing call review total')
    result = {key: counts.get(key, 0) for key in KEYS}
    if (result['site_observations'] != sum(result[key] for key in KEYS[2:6])
            or result['targets'] != result['target_decoded'] + result['target_not_decoded']
            or result['targets'] != result['target_has_decoded_source'] + result['target_no_decoded_source']
            or result['targets'] > result['site_observations']
            or result['target_has_decoded_source'] > result['site_decoded_same_word'] + result['site_decoded_different_word']):
        raise ValueError('Call review partition mismatch')
    return result


def review(elf, cache, audit, reviewer):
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
        counts = read_counts(rd.run_tool(reviewer, (elf, cache, export), 'Call review failed'))
    rd.require_unchanged(row, before)
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--elf', type=Path, required=True)
    parser.add_argument('--cache', type=Path, required=True)
    parser.add_argument('--production-audit', required=True)
    parser.add_argument('--reviewer', required=True)
    args = parser.parse_args()
    try:
        counts = review(args.elf, args.cache, [args.production_audit], [args.reviewer])
    except (OSError, ValueError, RecursionError):
        print('Direct-call review failed', file=sys.stderr)
        return 1
    print(json.dumps(counts, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
