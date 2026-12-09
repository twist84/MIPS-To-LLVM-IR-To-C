"""Synthetic checkout/build orchestration contracts; no retail data."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import reconcile_discovery as rd
import run_private_reconciliation as pr


class PrivateRunTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()
        self.parent = self.root / 'parent'
        self.reference = self.root / 'reference'
        self.parent.mkdir()
        self.reference.mkdir()
        self.sha = 'a' * 40
        self.manifest = self.root / 'builds.json'
        rows = {}
        for index, key in enumerate(rd.BUILD_IDS):
            elf = self.root / f'{key}.elf'
            elf.write_bytes(bytes([index]))
            rows[key] = {'elf': elf.name}
        self.manifest.write_text(json.dumps(rows), encoding='utf-8')

    def test_checkout_contract(self):
        with patch.object(pr, 'git', side_effect=[str(self.parent), self.sha, '']):
            pr.verify_checkout(self.parent, self.sha)
        for responses in ([str(self.root)], [str(self.parent), 'b' * 40],
                          [str(self.parent), self.sha, ' M tracked.cpp']):
            with self.subTest(responses=responses), patch.object(pr, 'git', side_effect=responses):
                with self.assertRaises(ValueError):
                    pr.verify_checkout(self.parent, self.sha)

    def test_gitlink_and_reference_pin(self):
        pin = self.parent / 'tests_reference' / 'revision.txt'
        pin.parent.mkdir()
        pin.write_text('c' * 40 + '\n', encoding='ascii')
        with patch.object(pr, 'verify_checkout') as verify, patch.object(
                pr, 'git', return_value='160000 commit ' + 'b' * 40 + '\tr5900'):
            pr.verify_sources(self.parent, self.reference, self.sha)
        self.assertEqual([call.args for call in verify.call_args_list],
                         [(self.parent, self.sha), (self.parent / 'r5900', 'b' * 40),
                          (self.reference, 'c' * 40)])
        with patch.object(pr, 'verify_checkout'), patch.object(pr, 'git', return_value=''):
            with self.assertRaises(ValueError):
                pr.verify_sources(self.parent, self.reference, self.sha)

    def test_private_manifest_preflight(self):
        rows = pr.private_rows(self.manifest, self.parent, self.reference)
        self.assertEqual(tuple(rows), rd.BUILD_IDS)
        original = json.loads(self.manifest.read_text())
        inside = self.parent / 'private.elf'
        inside.write_bytes(b'x')
        original['usa_retail']['elf'] = str(inside)
        self.manifest.write_text(json.dumps(original))
        with self.assertRaisesRegex(ValueError, 'outside source'):
            pr.private_rows(self.manifest, self.parent, self.reference)

    def test_build_arguments(self):
        work = self.root / 'build'
        with patch.object(pr, 'cmake') as cmake, patch.object(Path, 'is_file', return_value=True):
            recompiler, audit, consumer = pr.build_tools(self.parent, self.reference, work, 3)
        self.assertEqual(cmake.call_count, 6)
        self.assertIn('-DMIPS_BUILD_EE_REFERENCE_TESTS=OFF', cmake.call_args_list[2].args)
        self.assertEqual(cmake.call_args_list[3].args[-3:], ('--target', 'ee_recomp', 'ee_discovery_audit'))
        self.assertIn('-DMIPS_BUILD_R5900=OFF', cmake.call_args_list[4].args)
        self.assertTrue(Path(recompiler[0]).name.startswith('ee_recomp'))
        self.assertTrue(Path(audit[0]).name.startswith('ee_discovery_audit'))
        self.assertTrue(Path(consumer[0]).name.startswith('ee_reference_discovery_test'))

    def test_run_and_cleanup(self):
        with patch.object(pr, 'verify_sources') as verify, patch.object(
                pr, 'build_tools', return_value=(['recomp'], ['audit'], ['consumer'])) as build, patch.object(
                rd, 'reconcile_four', return_value={'synthetic': True}) as reconcile:
            self.assertEqual(pr.run(self.parent, self.reference, self.sha, self.manifest, 2), {'synthetic': True})
        self.assertEqual(verify.call_count, 3)
        self.assertFalse(build.call_args.args[2].exists())
        self.assertEqual(reconcile.call_args.args[1:], (['audit'], ['consumer'], ['recomp']))

    def test_input_changed_during_build(self):
        def mutate(*_args):
            (self.root / 'usa_retail.elf').write_bytes(b'changed')
            return ['recomp'], ['audit'], ['consumer']
        with patch.object(pr, 'verify_sources'), patch.object(pr, 'build_tools', side_effect=mutate), patch.object(
                rd, 'reconcile_four') as reconcile:
            with self.assertRaisesRegex(ValueError, 'Input changed'):
                pr.run(self.parent, self.reference, self.sha, self.manifest, 2)
        reconcile.assert_not_called()


if __name__ == '__main__':
    unittest.main(verbosity=2)
