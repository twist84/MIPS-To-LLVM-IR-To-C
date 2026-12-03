"""Timing-1 native pair preparation: supported subset and atomic selection."""
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools_r5900'))
import prepare_ps2_patch_runtime as runtime


class RuntimePairTests(unittest.TestCase):
    def test_runtime_link_identity(self):
        recorded = {'sources': {'a.h': 'hash'}, 'publisher': 'publisher', 'linker': 'linker',
                    'toolchain': {'schema': 'ee-link-toolchain-v1',
                                  'compiler': {'path': 'clang++', 'sha256': 'hash'},
                                  'linkers': [{'path': 'link', 'sha256': 'hash'}],
                                  'platform': 'win32', 'data_dispatch': True,
                                  'environment': {'PATH': 'old', 'LIB': 'old'}}}
        current = deepcopy(recorded)
        current['toolchain']['environment']['PATH'] = 'new'
        self.assertFalse(runtime.link_identity_matches(recorded, current))
        self.assertTrue(runtime.link_identity_matches(recorded, current, runtime=True))
        for key in ('sources', 'publisher', 'linker'):
            bad = deepcopy(current)
            bad[key] = 'changed'
            self.assertFalse(runtime.link_identity_matches(recorded, bad, runtime=True))
        for key in ('compiler', 'linkers', 'platform', 'data_dispatch'):
            bad = deepcopy(current)
            bad['toolchain'][key] = 'changed'
            self.assertFalse(runtime.link_identity_matches(recorded, bad, runtime=True))
        bad = deepcopy(current)
        bad['toolchain']['environment']['EXTRA'] = 'changed'
        self.assertFalse(runtime.link_identity_matches(recorded, bad, runtime=True))
        bad = deepcopy(current)
        bad['toolchain']['environment']['PATH'] = None
        self.assertFalse(runtime.link_identity_matches(recorded, bad, runtime=True))

    def test_plan_subset(self):
        row = {'address': '0x00100000', 'old_word': '0x12345678', 'new_word': '0x00000000',
               'timing': 1, 'executable': True, 'status': 'file_backed'}
        self.assertEqual(runtime.plan_bytes({'writes': [row]}),
                         b'ps2-executable-vsync-v1\n1\n00100000 12345678 00000000\n')
        for field, value in (('timing', 0), ('timing', 2), ('executable', False),
                             ('status', 'unmapped'), ('address', '0x00100001'),
                             ('address', '0x02000000'), ('old_word', '-1'),
                             ('new_word', '0x100000000')):
            with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                runtime.plan_bytes({'writes': [dict(row, **{field: value})]})
        typed = {'schema': 'ps2-static-patch-projection-v2',
                 'writes': [dict(row, new_word='0x00005678')],
                 'executable_spans': [{'address': row['address'], 'byte_mask': '0xffff0000'}]}
        self.assertEqual(runtime.plan_bytes(typed),
                         b'ps2-executable-vsync-v2\n1\n00100000 12345678 00005678 ffff0000\n')
        for mask in ('0', '0xff000000', '0xfffe0000', '0x1ffff0000'):
            with self.subTest(mask=mask), self.assertRaises(ValueError):
                runtime.plan_bytes(dict(typed, executable_spans=[{'address': row['address'], 'byte_mask': mask}]))
        with self.assertRaises(ValueError):
            runtime.plan_bytes(dict(typed, executable_spans=[]))
        for writes in ([], [row, row]):
            with self.assertRaises(ValueError):
                runtime.plan_bytes({'writes': writes})

    def test_pair_publication_and_integrity(self):
        pub = runtime.pub
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            elf, patches, bundle, generation = (root / name for name in ('original.elf', 'patches', 'bundle', 'generation'))
            elf.write_bytes(b'original')
            bundle.mkdir()
            (bundle / 'patched.elf').write_bytes(b'patched')
            (bundle / 'projection.json').write_bytes(b'projection')
            projection = {'original_elf': {'sha256': hashlib.sha256(b'original').hexdigest()},
                          'projected_elf': {'sha256': hashlib.sha256(b'patched').hexdigest()},
                          'writes': [{'address': '0x00100000', 'old_word': '0x12345678', 'new_word': '0x00000000',
                                      'timing': 1, 'executable': True, 'status': 'file_backed'}]}
            source = generation / 'original' / 'ir'
            source.mkdir(parents=True)
            (source / 'ee_functions.json').write_bytes(b'original metadata')
            (generation / 'matched-comparison.json').write_bytes(b'comparison')
            (bundle / 'ee_functions.json').write_bytes(b'projected metadata')
            target = {'target_triple': 'synthetic'}
            link_id = {'toolchain': {'id': 'test'}}
            report = {'key': 'matched', 'native': {'target': target}, 'arms': {
                'original': {'modules': 1, 'metadata_sha256': pub.digest(source, 'ee_functions.json')},
                'projected': {'modules': 1, 'metadata_sha256': pub.digest(bundle, 'ee_functions.json')}}}
            static = {'key': 'publication', 'inputs': {'generation': report['key'],
                      'comparison_sha256': pub.digest(generation, 'matched-comparison.json'),
                      'projection': projection, 'target': target, 'opt': 0, 'link': link_id,
                      'metadata_sha256': report['arms']['projected']['metadata_sha256']}}
            calls = []

            def make_library(output):
                output.write_bytes(b'library')
                output.with_name(output.name + '.link.json').write_text(json.dumps({
                    'complete': True, 'backend': 'llvm', 'library': pub.LIB, 'target_triple': 'synthetic',
                    'function_count': 1, 'object_count': 1, 'library_size_bytes': output.stat().st_size,
                    'library_sha256': pub.digest(output.parent, output.name),
                    'toolchain_identity': link_id['toolchain']}), encoding='utf-8')

            def fake_link(command, **kwargs):
                calls.append(command)
                make_library(Path(command[4]))

            make_library(bundle / pub.LIB)
            static['files'] = {name: pub.digest(bundle, name) for name in pub.FILES}
            (bundle / 'publication.json').write_text(json.dumps(static), encoding='utf-8')
            args = (elf, patches, bundle, generation, root / 'recomp', root / 'coverage', root / 'receipt')
            with patch.object(runtime, 'GENERATED_DIR', root / 'generated'), \
                    patch.object(pub, 'validate_generation', return_value=('game', projection, report)), \
                    patch.object(pub, 'validate_bundle', return_value=static), \
                    patch.object(pub, 'authenticate_projection', return_value=('game', projection)), \
                    patch.object(pub, 'native_identity', return_value=target), \
                    patch.object(pub, 'link_identity', return_value=link_id):
                with patch.object(runtime.subprocess, 'run', side_effect=subprocess.CalledProcessError(1, 'link')):
                    with self.assertRaises(subprocess.CalledProcessError):
                        runtime.prepare(*args)
                self.assertEqual(list((root / 'generated' / 'patches' / 'game').iterdir()), [])
                with patch.object(runtime.subprocess, 'run', side_effect=fake_link):
                    pair = runtime.prepare(*args)
                    self.assertEqual(runtime.prepare(*args), pair)
                    self.assertEqual(len(calls), 1)
                    self.assertFalse(runtime.validate_pair(pair, elf, patches)['runtime_launch_allowed'])
                    for name in (runtime.PLAN, 'original.elf', 'projected/' + pub.LIB, 'original/' + pub.LIB):
                        path = pair / name
                        original = path.read_bytes()
                        path.write_bytes(b'tampered')
                        with self.assertRaises(ValueError):
                            runtime.validate_pair(pair, elf, patches)
                        path.write_bytes(original)
                    wrong = deepcopy(static)
                    wrong['inputs']['generation'] = 'wrong'
                    with patch.object(pub, 'validate_bundle', return_value=wrong), self.assertRaises(ValueError):
                        runtime.prepare(*args)
                    self.assertEqual(len(calls), 1)


if __name__ == '__main__':
    unittest.main()
