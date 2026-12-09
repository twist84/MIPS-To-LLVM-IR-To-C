"""Synthetic archive staging contracts with no retail inputs."""
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import warnings
import zipfile

import reconcile_discovery as rd
import run_private_reconciliation as pr


def image(index):
    data = bytearray(52)
    data[:7] = b'\x7fELF\x01\x01\x01'
    struct.pack_into('<HH', data, 16, 2, 8)
    data[-1] = index
    return data


class ArchiveTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.parent = self.root / 'parent'
        self.reference = self.root / 'reference'
        self.archive = self.root / 'input.zip'
        self.manifest = self.root / 'manifest.json'
        self.rows = {key: {'elf': f'{key}/original.elf'} for key in rd.BUILD_IDS}
        self.manifest.write_text(json.dumps(self.rows))
        with zipfile.ZipFile(self.archive, 'w') as archive:
            for index, row in enumerate(self.rows.values()):
                archive.writestr(row['elf'], image(index))
            archive.writestr('unrelated.txt', b'ignored')

    def stage(self):
        return pr.private_rows(self.manifest, self.parent, self.reference,
                               self.archive, self.root / 'stage')

    def test_selected_members_only(self):
        rows = self.stage()
        self.assertEqual(tuple(rows), rd.BUILD_IDS)
        self.assertEqual(len(list((self.root / 'stage').iterdir())), 4)
        for index, key in enumerate(rd.BUILD_IDS):
            self.assertEqual(rows[key]['elf'].read_bytes(), image(index))

    def test_duplicate_member_name(self):
        with warnings.catch_warnings():
            warnings.simplefilter('ignore', UserWarning)
            with zipfile.ZipFile(self.archive, 'a') as archive:
                archive.writestr(self.rows['usa_retail']['elf'], image(9))
        with self.assertRaisesRegex(ValueError, 'Ambiguous'):
            self.stage()

    def test_missing_member(self):
        self.rows['usa_retail']['elf'] = 'missing.elf'
        self.manifest.write_text(json.dumps(self.rows))
        with self.assertRaisesRegex(ValueError, 'Missing or invalid'):
            self.stage()

    def test_invalid_elf(self):
        with zipfile.ZipFile(self.archive, 'a') as archive:
            archive.writestr('invalid.elf', bytes(52))
        self.rows['usa_retail']['elf'] = 'invalid.elf'
        self.manifest.write_text(json.dumps(self.rows))
        with self.assertRaisesRegex(ValueError, 'Expected little-endian'):
            self.stage()

    def test_repeated_member(self):
        self.rows['usa_retail'] = self.rows['japan_retail']
        self.manifest.write_text(json.dumps(self.rows))
        with self.assertRaisesRegex(ValueError, 'Repeated archive'):
            self.stage()

    def test_cleanup_on_failed_build(self):
        with patch.object(pr, 'verify_sources'), patch.object(
                pr, 'build_tools', side_effect=ValueError('build failed')) as build:
            with self.assertRaisesRegex(ValueError, 'build failed'):
                pr.run(self.parent, self.reference, 'a' * 40, self.manifest, 2, self.archive)
        self.assertFalse(build.call_args.args[2].exists())


if __name__ == '__main__':
    unittest.main(verbosity=2)
