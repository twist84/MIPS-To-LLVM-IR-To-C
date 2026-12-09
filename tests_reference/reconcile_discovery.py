"""Local development-only EE discovery reconciliation (Python 3.12+, stdlib)."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

MAX_LIST = 16 * 1024 * 1024
MAX_ELF = 256 * 1024 * 1024
MAX_ENTRIES = 1_000_000
BUILD_IDS = ('usa_retail', 'europe_retail', 'europe_beta', 'japan_retail')
STATIC = ('elf_entry', 'stt_func', 'direct_call', 'address_taken_heuristic',
          'static_indirect_call')
RUNTIME = ('runtime_cache_miss', 'runtime_table_sibling')
SHARED = ('shared_retained', 'shared_withheld', 'shared_conflicting')
REFERENCE = SHARED + ('reference_only_retained', 'reference_only_withheld',
                      'reference_only_conflicting')
PRODUCTION = SHARED + ('production_only_mapped', 'production_only_unmapped')
REF_LABELS = ('elf_entry', 'symbol', 'call', 'frame', 'leaf', 'tail_stub',
              'pointer', 'array_slot', 'family_member', 'mixed_pointer',
              'pointer_only', 'path_hint', 'text_hint', 'identifier_hint',
              'small_scalar_hint', 'section_conflict')
PROD_LABELS = STATIC + RUNTIME + ('unattributed', 'multiple_sources')
HISTORY = ('historical_records', 'historical_matched', 'historical_outside_inventory')
KEYS = (('production_entries', 'reference_records') + REFERENCE + PRODUCTION[3:] + HISTORY
        + tuple(f'{bucket}_reference_{label}' for bucket in REFERENCE for label in REF_LABELS)
        + tuple(f'{bucket}_{label}' for bucket in PRODUCTION for label in PROD_LABELS))


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('Duplicate JSON property')
        result[key] = value
    return result


def invalid_constant(_value):
    raise ValueError('Invalid JSON constant')


def parse_json(data):
    result = json.loads(data, object_pairs_hook=unique_object, parse_constant=invalid_constant)
    if not isinstance(result, dict):
        raise ValueError('Expected JSON object')
    return result


def read_limited(path, limit):
    with path.open('rb') as stream:
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError('Input exceeds size limit')
    return data


def digest(path):
    if not path.is_file():
        raise ValueError('Missing input file')
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def identities(row):
    if row['elf'].stat().st_size > MAX_ELF:
        raise ValueError('ELF exceeds reconciliation limit')
    return {key: digest(path) for key, path in row.items()}


def require_unchanged(row, before):
    if identities(row) != before:
        raise ValueError('Input changed during reconciliation')


def read_cache_fingerprint(cache):
    with cache.open('rb') as stream:
        header = stream.read(16)
    if len(header) != 16 or header[:8] != b'EEIDXC02':
        raise ValueError('Unexpected cache format')
    value = int.from_bytes(header[8:], 'little')
    if not value:
        raise ValueError('Invalid cache fingerprint')
    return value


def label_map(value, allowed, historical=False):
    if not isinstance(value, dict) or len(value) > MAX_ENTRIES:
        raise ValueError('Invalid evidence map')
    result = {}
    for address, labels in value.items():
        if not re.fullmatch(r'0x[0-9a-fA-F]{1,8}', address):
            raise ValueError('Invalid entry address')
        pc = int(address, 16)
        if pc % 4 or pc in result:
            raise ValueError('Unaligned or duplicate normalized address')
        if (not isinstance(labels, list) or any(not isinstance(x, str) or x not in allowed
                                                for x in labels)
                or len(set(labels)) != len(labels) or (historical and not labels)):
            raise ValueError('Unknown, duplicate or empty historical evidence label')
        result[pc] = set(labels)
    return result


def run_tool(command, arguments, failure, capture=True):
    # Child diagnostics may contain private paths or addresses; never forward them.
    with tempfile.TemporaryFile() as output:
        completed = subprocess.run([*command, *map(str, arguments)], check=False,
                                   stdout=output if capture else subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        if completed.returncode != 0:
            raise ValueError(failure)
        output.seek(0)
        data = output.read(MAX_LIST + 1)
    if len(data) > MAX_LIST:
        raise ValueError('Tool report exceeds limit')
    return data


def read_aggregate(lines):
    counts = {}
    for line in lines:
        for token in line.split(' '):
            match = re.fullmatch(r'([a-z_]+)=([0-9]{1,7})', token)
            if not match:
                raise ValueError('Malformed aggregate token')
            key, value = match[1], int(match[2])
            if key not in KEYS or key in counts or value > MAX_ENTRIES:
                raise ValueError('Unexpected or duplicate aggregate field')
            counts[key] = value
    if set(counts) != set(KEYS):
        raise ValueError('Incomplete aggregate report')
    if (counts['reference_records'] != sum(counts[k] for k in REFERENCE)
            or counts['production_entries'] != sum(counts[k] for k in PRODUCTION)
            or counts[HISTORY[0]] != counts[HISTORY[1]] + counts[HISTORY[2]]
            or counts[HISTORY[1]] > counts['production_entries']):
        raise ValueError('Aggregate partition mismatch')
    for bucket in REFERENCE:
        if any(counts[f'{bucket}_reference_{label}'] > counts[bucket] for label in REF_LABELS):
            raise ValueError('Reference evidence exceeds bucket')
    for bucket in PRODUCTION:
        if any(counts[f'{bucket}_{label}'] > counts[bucket] for label in PROD_LABELS):
            raise ValueError('Production evidence exceeds bucket')
        if counts[f'{bucket}_multiple_sources'] + counts[f'{bucket}_unattributed'] > counts[bucket]:
            raise ValueError('Contradictory provenance aggregate')
    return {key: counts[key] for key in KEYS}


def reconcile(row, audit, consumer):
    before = identities(row)
    fingerprint = read_cache_fingerprint(row['cache'])
    report = parse_json(run_tool(audit, (row['elf'], row['cache']), 'Production audit failed'))
    if report.get('source') != 'EEIDXC02':
        raise ValueError('Unexpected production audit source')
    inventory = label_map(report.get('entry_sources'), STATIC)
    history = {}
    if 'ledger' in row:
        ledger = parse_json(read_limited(row['ledger'], MAX_LIST))
        identity = ledger.get('elf_sha256')
        if not isinstance(identity, str) or identity.lower() != before['elf']:
            raise ValueError('Historical ledger ELF identity mismatch')
        history = label_map(ledger.get('entries'), RUNTIME, historical=True)
    matched = inventory.keys() & history.keys()
    for pc in matched:
        inventory[pc].update(history[pc])
    require_unchanged(row, before)
    with tempfile.TemporaryDirectory(prefix='ee-reconcile-') as temporary:
        export = Path(temporary) / 'provenance.tsv'
        data = (f'EEIDXC02\t{fingerprint:016x}\n' + ''.join(
            f'0x{pc:08x}\t{",".join(sorted(labels)) or "-"}\n'
            for pc, labels in sorted(inventory.items()))).encode('ascii')
        if len(data) > MAX_LIST:
            raise ValueError('Provenance export exceeds limit')
        export.write_bytes(data)
        lines = run_tool(consumer, ('--reconcile-provenance', row['elf'], export),
                         'Reference reconciliation failed').decode('ascii').splitlines()
    require_unchanged(row, before)
    lines.append(f'{HISTORY[0]}={len(history)} {HISTORY[1]}={len(matched)} '
                 f'{HISTORY[2]}={len(history) - len(matched)}')
    result = read_aggregate(lines)
    if result['production_entries'] != len(inventory):
        raise ValueError('Production inventory count mismatch')
    return result


def read_manifest(data, cold=False):
    rows = parse_json(data)
    if set(rows) != set(BUILD_IDS):
        raise ValueError('Expected exactly four named builds')
    required = {'elf'} if cold else {'elf', 'cache'}
    for row in rows.values():
        if (not isinstance(row, dict) or not required <= row.keys()
                or not row.keys() <= required | {'ledger'}
                or any(not isinstance(x, str) or not x.strip() for x in row.values())):
            raise ValueError('Invalid build manifest fields')
    return {key: rows[key] for key in BUILD_IDS}


def preflight(rows):
    before = {key: identities(row) for key, row in rows.items()}
    for field in ('elf', 'cache'):
        values = [row[field] for row in before.values() if field in row]
        if len(set(values)) != len(values):
            raise ValueError('Repeated ELF or cache identity across builds')
    return before


def reconcile_four(rows, audit, consumer, recompiler=None):
    before = preflight(rows)
    with tempfile.TemporaryDirectory(prefix='ee-four-builds-') as temporary:
        actual = {key: dict(row) for key, row in rows.items()}
        if recompiler is not None:
            for key, row in actual.items():
                out = Path(temporary) / key
                # Full fixed-point discovery precedes the emission cap; no explicit seed.
                run_tool(recompiler, (row['elf'], out, '--max-functions=1'),
                         'Cold recompiler failed', capture=False)
                cache = out / 'ee_discovery_cache.bin'
                if not cache.is_file() or cache.stat().st_size < 36:
                    raise ValueError('Cold discovery snapshot missing')
                require_unchanged(rows[key], before[key])
                row['cache'] = cache
        actual_before = preflight(actual)
        builds = {key: reconcile(row, audit, consumer) for key, row in actual.items()}
        for key, row in actual.items():
            require_unchanged(row, actual_before[key])
            require_unchanged(rows[key], before[key])
    return {'schema': 'ee-four-build-reconciliation-v1',
            'scope': 'same_image_entry_reconciliation', 'builds': builds}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='mode', required=True)
    for mode in ('single', 'four', 'cold'):
        command = sub.add_parser(mode)
        command.add_argument('--production-audit', required=True)
        command.add_argument('--consumer', required=True)
        if mode == 'single':
            command.add_argument('--elf', type=Path, required=True)
            command.add_argument('--cache', type=Path, required=True)
            command.add_argument('--ledger', type=Path)
        else:
            command.add_argument('--manifest', type=Path, required=True)
            if mode == 'cold':
                command.add_argument('--recompiler', required=True)
    args = parser.parse_args()
    try:
        audit, consumer = [args.production_audit], [args.consumer]
        if args.mode == 'single':
            row = {key: getattr(args, key) for key in ('elf', 'cache', 'ledger')
                   if getattr(args, key) is not None}
            result = reconcile(row, audit, consumer)
            print(' '.join(f'{key}={value}' for key, value in result.items()))
        else:
            manifest = args.manifest.resolve()
            rows = read_manifest(read_limited(manifest, 64 * 1024), args.mode == 'cold')
            rows = {key: {field: (manifest.parent / value).resolve() for field, value in row.items()}
                    for key, row in rows.items()}
            result = reconcile_four(rows, audit, consumer,
                                    [args.recompiler] if args.mode == 'cold' else None)
            print(json.dumps(result, indent=2))
    except (OSError, UnicodeError, RecursionError):
        print('Reconciliation input or tool I/O failed', file=sys.stderr)
        return 1
    except ValueError as error:
        print(f'Reconciliation failed: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
