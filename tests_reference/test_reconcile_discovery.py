"""Synthetic subprocess, manifest and accounting contracts; no retail inputs."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

import reconcile_discovery as rd

MOCK = r'''
import json
from pathlib import Path
import struct
import sys
mode, *args = sys.argv[1:]
if mode == 'audit':
    elf, cache = map(Path, args)
    if elf.with_suffix('.audit_fail').exists():
        sys.exit(4)
    print(elf.with_suffix('.report').read_text())
    if elf.with_suffix('.mutate').exists():
        with cache.open('ab') as stream:
            stream.write(b'changed')
elif mode == 'consumer':
    option, elf, export = args
    elf, export = Path(elf), Path(export)
    elf.with_suffix('.marker').write_text(str(export))
    if option != '--reconcile-provenance' or export.read_bytes() != elf.with_suffix('.expected').read_bytes():
        sys.exit(5)
    if elf.with_suffix('.consumer_fail').exists():
        sys.exit(6)
    print(elf.with_suffix('.counts').read_text())
elif mode == 'recompile':
    elf, out, cap = args
    elf, out = Path(elf), Path(out)
    if cap != '--max-functions=1' or out.exists():
        sys.exit(7)
    elf.with_suffix('.cold_marker').write_text(str(out))
    out.mkdir()
    if not elf.with_suffix('.no_cache').exists():
        (out / 'ee_discovery_cache.bin').write_bytes(b'EEIDXC02' + struct.pack('<Q', elf.read_bytes()[0]) + bytes(20))
else:
    sys.exit(8)
'''


def aggregate_fixture():
    counts = dict.fromkeys(rd.KEYS, 0)
    counts.update(production_entries=2, reference_records=2, shared_retained=2,
                  shared_retained_elf_entry=1, shared_retained_unattributed=1,
                  shared_retained_reference_elf_entry=1)
    return counts


def lines(counts):
    return [f'{key}={value}' for key, value in counts.items()]


class AdapterTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.mock = self.root / 'mock.py'
        self.mock.write_text(MOCK, encoding='utf-8')
        self.audit = [sys.executable, str(self.mock), 'audit']
        self.consumer = [sys.executable, str(self.mock), 'consumer']
        self.recompiler = [sys.executable, str(self.mock), 'recompile']
        self.row = self.make_row('fixture', 1)

    def make_row(self, name, identity):
        elf = self.root / f'{name}.elf'
        cache = self.root / f'{name}.cache'
        elf.write_bytes(bytes([identity, 2, 3, 4]))
        cache.write_bytes(b'EEIDXC02' + struct.pack('<Q', identity) + bytes(20))
        elf.with_suffix('.report').write_text('{"source":"EEIDXC02","entry_sources":{"0x1000":["elf_entry"],"0x2000":[]}}')
        elf.with_suffix('.expected').write_bytes(f'EEIDXC02\t{identity:016x}\n0x00001000\telf_entry\n0x00002000\t-\n'.encode())
        elf.with_suffix('.counts').write_text('\n'.join(lines({k: v for k, v in aggregate_fixture().items() if k not in rd.HISTORY})))
        return {'elf': elf, 'cache': cache}

    def ledger(self, entries, digest=None):
        elf = self.row['elf']
        path = elf.with_suffix('.json')
        path.write_text('{"elf_sha256":' + json.dumps(digest or rd.digest(elf)) + ',"entries":' + entries + '}')
        self.row['ledger'] = path

    def run_adapter(self):
        return rd.reconcile(self.row, self.audit, self.consumer)

    def assert_clean(self):
        marker = self.row['elf'].with_suffix('.marker')
        self.assertTrue(marker.is_file())
        self.assertFalse(Path(marker.read_text()).exists())

    def reject_before_consumer(self):
        with self.assertRaises(ValueError):
            self.run_adapter()
        self.assertFalse(self.row['elf'].with_suffix('.marker').exists())

    def test_static_only(self):
        self.assertEqual(self.run_adapter(), aggregate_fixture())
        self.assert_clean()

    def test_matched_and_outside(self):
        self.ledger('{"0x00001000":["runtime_cache_miss"],"0x2000":["runtime_table_sibling"],"0x3000":["runtime_cache_miss"]}')
        self.row['elf'].with_suffix('.expected').write_bytes(b'EEIDXC02\t0000000000000001\n0x00001000\telf_entry,runtime_cache_miss\n0x00002000\truntime_table_sibling\n')
        counts = aggregate_fixture()
        counts.update(shared_retained_unattributed=0, shared_retained_runtime_cache_miss=1,
                      shared_retained_runtime_table_sibling=1, shared_retained_multiple_sources=1)
        self.row['elf'].with_suffix('.counts').write_text('\n'.join(lines({k: v for k, v in counts.items() if k not in rd.HISTORY})))
        counts.update(historical_records=3, historical_matched=2, historical_outside_inventory=1)
        self.assertEqual(self.run_adapter(), counts)
        self.assert_clean()

    def test_wrong_identity(self):
        self.ledger('{}', '0' * 64)
        self.reject_before_consumer()

    def test_wrong_ledger_label(self):
        self.ledger('{"0x1000":["direct_call"]}')
        self.reject_before_consumer()

    def test_duplicate_normalized_address(self):
        self.ledger('{"0x1000":["runtime_cache_miss"],"0x00001000":["runtime_table_sibling"]}')
        self.reject_before_consumer()

    def test_empty_historical_evidence(self):
        self.ledger('{"0x1000":[]}')
        self.reject_before_consumer()

    def test_duplicate_label(self):
        self.ledger('{"0x1000":["runtime_cache_miss","runtime_cache_miss"]}')
        self.reject_before_consumer()

    def test_unaligned_address(self):
        self.ledger('{"0x1001":["runtime_cache_miss"]}')
        self.reject_before_consumer()

    def test_duplicate_report_property(self):
        self.row['elf'].with_suffix('.report').write_text('{"source":"EEIDXC02","source":"EEIDXC02","entry_sources":{}}')
        self.reject_before_consumer()

    def test_historical_label_in_static_report(self):
        self.row['elf'].with_suffix('.report').write_text('{"source":"EEIDXC02","entry_sources":{"0x1000":["runtime_cache_miss"]}}')
        self.reject_before_consumer()

    def test_audit_failure(self):
        self.row['elf'].with_suffix('.audit_fail').touch()
        self.reject_before_consumer()

    def test_consumer_failure_cleanup(self):
        self.row['elf'].with_suffix('.consumer_fail').touch()
        with self.assertRaisesRegex(ValueError, 'Reference reconciliation failed'):
            self.run_adapter()
        self.assert_clean()

    def test_cache_changed(self):
        self.row['elf'].with_suffix('.mutate').touch()
        self.reject_before_consumer()

    def four_rows(self, cold=False):
        rows = {key: self.make_row(key, i + 10) for i, key in enumerate(rd.BUILD_IDS)}
        if cold:
            for row in rows.values():
                del row['cache']
        return rows

    def test_four_success(self):
        rows = self.four_rows()
        result = rd.reconcile_four(rows, self.audit, self.consumer)
        self.assertEqual(tuple(result['builds']), rd.BUILD_IDS)
        self.assertEqual(list(result['builds'].values()), [aggregate_fixture()] * 4)

    def test_four_duplicate_identity(self):
        rows = self.four_rows()
        rows[rd.BUILD_IDS[1]]['elf'] = rows[rd.BUILD_IDS[0]]['elf']
        with self.assertRaisesRegex(ValueError, 'Repeated'):
            rd.reconcile_four(rows, self.audit, self.consumer)
        self.assertFalse(any(row['elf'].with_suffix('.marker').exists() for row in rows.values()))

    def test_cold_success_and_cleanup(self):
        rows = self.four_rows(cold=True)
        result = rd.reconcile_four(rows, self.audit, self.consumer, self.recompiler)
        self.assertEqual(list(result['builds'].values()), [aggregate_fixture()] * 4)
        for row in rows.values():
            self.assertFalse(Path(row['elf'].with_suffix('.cold_marker').read_text()).exists())

    def test_cold_missing_cache_cleanup(self):
        rows = self.four_rows(cold=True)
        elf = rows[rd.BUILD_IDS[0]]['elf']
        elf.with_suffix('.no_cache').touch()
        with self.assertRaisesRegex(ValueError, 'snapshot missing'):
            rd.reconcile_four(rows, self.audit, self.consumer, self.recompiler)
        self.assertFalse(Path(elf.with_suffix('.cold_marker').read_text()).exists())


class ContractTests(unittest.TestCase):
    def test_manifest_contracts(self):
        manifest = {key: {'elf': f'{key}.elf', 'cache': f'{key}.bin'} for key in rd.BUILD_IDS}
        manifest['japan_retail']['ledger'] = 'ledger.json'
        encoded = json.dumps(manifest)
        self.assertEqual(rd.read_manifest(encoded), manifest)
        cold = {key: {k: v for k, v in row.items() if k != 'cache'} for key, row in manifest.items()}
        cold_encoded = json.dumps(cold)
        self.assertEqual(rd.read_manifest(cold_encoded, cold=True), cold)
        bad = [('{}', False), (encoded.replace('europe_beta"', 'usa_retail"'), False),
               (encoded.replace('"elf": "europe_beta.elf", ', ''), False),
               (encoded.replace('"cache": "japan_retail.bin"', '"cache": "a", "cache": "b"'), False),
               (encoded.replace('"ledger"', '"unexpected"'), False),
               (cold_encoded, False), (encoded, True),
               (cold_encoded.replace('"elf": "europe_beta.elf"', '"cache": "x"'), True)]
        for value, mode in bad:
            with self.subTest(value=value, cold=mode), self.assertRaises(ValueError):
                rd.read_manifest(value, cold=mode)

    def test_aggregate_contracts(self):
        fixture = aggregate_fixture()
        fixture.update(production_entries=3, reference_records=3, reference_only_withheld=1,
                       production_only_mapped=1, shared_retained_direct_call=1,
                       shared_retained_multiple_sources=1, production_only_mapped_unattributed=1,
                       reference_only_withheld_reference_pointer_only=1,
                       historical_records=2, historical_matched=1, historical_outside_inventory=1)
        good = lines(fixture)
        self.assertEqual(rd.read_aggregate(good), fixture)
        bad = [good + ['production_entries=3'], good + ['unexpected=0'],
               [x for x in good if not x.startswith('reference_records=')]]
        for key, value in [('production_entries', 4), ('historical_matched', 2),
                           ('shared_retained_reference_elf_entry', 3),
                           ('shared_retained_unattributed', 2), ('production_entries', -3)]:
            bad.append(lines({**fixture, key: value}))
        for value in bad:
            with self.subTest(value=value[:2]), self.assertRaises(ValueError):
                rd.read_aggregate(value)


if __name__ == '__main__':
    unittest.main(verbosity=2)
