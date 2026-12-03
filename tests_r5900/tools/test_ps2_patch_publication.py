"""Offline patch publication, atomic failure, integrity and reuse tests."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools_r5900'))
import publish_ps2_patch_cache as pub


class PublicationTests(unittest.TestCase):
    def test_atomic_publication_and_selection(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            generation = root / 'generation'
            projection = root / 'projection'
            projection.mkdir()
            source = generation / 'projected' / 'ir'
            source.mkdir(parents=True)
            (source / 'ee_functions.json').write_text('{}', encoding='utf-8')
            (generation / 'matched-comparison.json').write_text('{}', encoding='utf-8')
            for name in ('patched.elf', 'projection.json'):
                (projection / name).write_bytes(b'projection')
            identity = {'target_triple': 'synthetic'}
            link_id = {'toolchain': {'id': 'test'}}
            projection_id = {'groups': ['wide'], 'patch_sha256': 'test'}
            report = {'key': 'control', 'inputs': {'opt': 0}, 'native': {'target': identity},
                      'arms': {'projected': {'modules': 1, 'metadata_sha256': pub.digest(source, 'ee_functions.json')}}}
            args = (root / 'original.elf', root / 'patches', projection, generation,
                    root / 'recomp', root / 'coverage', root / 'receipt')
            calls = []

            def fake_link(command, **kwargs):
                calls.append(command)
                output = Path(command[4])
                output.write_bytes(b'native library')
                output.with_name(output.name + '.link.json').write_text(json.dumps({
                    'complete': True, 'backend': 'llvm', 'library': pub.LIB,
                    'target_triple': 'synthetic', 'function_count': 1, 'object_count': 1,
                    'library_sha256': pub.digest(output.parent, output.name),
                    'library_size_bytes': output.stat().st_size, 'toolchain_identity': link_id['toolchain']}), encoding='utf-8')

            with patch.object(pub, 'GENERATED_DIR', root / 'generated'), \
                    patch.object(pub, 'validate_generation', return_value=('game', projection_id, report)), \
                    patch.object(pub, 'authenticate_projection', return_value=('game', projection_id)), \
                    patch.object(pub, 'native_identity', return_value=identity), \
                    patch.object(pub, 'link_identity', return_value=link_id), \
                    patch.object(pub.subprocess, 'run', side_effect=subprocess.CalledProcessError(1, 'link')):
                with self.assertRaises(subprocess.CalledProcessError):
                    pub.publish(*args)
                directory = root / 'generated' / 'patches' / 'game'
                self.assertEqual(list(directory.iterdir()), [])
            with patch.object(pub, 'GENERATED_DIR', root / 'generated'), \
                    patch.object(pub, 'validate_generation', return_value=('game', projection_id, report)), \
                    patch.object(pub, 'authenticate_projection', return_value=('game', projection_id)), \
                    patch.object(pub, 'native_identity', return_value=identity), \
                    patch.object(pub, 'link_identity', return_value=link_id), \
                    patch.object(pub.subprocess, 'run', side_effect=fake_link):
                bundle = pub.publish(*args)
                self.assertEqual(pub.publish(*args), bundle)
                self.assertEqual(len(calls), 1)
                self.assertFalse(pub.validate_bundle(bundle, *args[:2])['runtime_timing_implemented'])
                self.assertEqual(list(directory.iterdir()), [bundle])
                with patch.object(pub, 'authenticate_projection', return_value=('game', {'groups': ['other']})):
                    with self.assertRaises(ValueError):
                        pub.validate_bundle(bundle, *args[:2])
                (bundle / pub.LIB).write_bytes(b'tampered')
                with self.assertRaises(ValueError):
                    pub.validate_bundle(bundle, *args[:2])
                with self.assertRaises(ValueError):
                    pub.publish(*args)
                self.assertEqual(len(calls), 1)
                self.assertEqual((bundle / pub.LIB).read_bytes(), b'tampered')


if __name__ == '__main__':
    unittest.main()
