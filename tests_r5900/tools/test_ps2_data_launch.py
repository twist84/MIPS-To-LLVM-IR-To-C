"""Bind data plans to the authenticated original native pair before explicit launch."""
from copy import deepcopy
import contextlib
import io
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools_r5900'))
import launch_ps2_data_patch as launch
from test_elf_patch_projection import fixture


class DataLaunchTests(unittest.TestCase):
    def test_binding_and_refusal(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            elf = root / 'game.elf'
            elf.write_bytes(fixture())
            _, identity = launch.game_identity(elf)
            pair = root / 'pair'
            pair.mkdir()
            (pair / 'runtime-pair.json').write_bytes(b'receipt')
            runner = root / 'runner'
            runner.write_bytes(b'runner')
            source = root / (identity['crc'] + '.pnach')
            source.write_text('[data]\npatch=1,EE,00100021,byte,000000AA\n'
                              '[code]\npatch=1,EE,00100004,word,00000000\n', encoding='utf-8')
            reference = {'generation': 'generation', 'comparison_sha256': 'comparison',
                         'metadata_sha256': 'metadata'}
            record = {'key': 'pair', 'inputs': {
                'projection': {'original_elf': identity}, 'generation': 'generation',
                'comparison_sha256': 'comparison', 'arms': {'original': {'metadata_sha256': 'metadata'}}},
                'files': {'original/' + launch.runtime.pub.LIB: 'library'}}
            args = (elf, pair, root, root, root, ['data'], runner)
            with patch.object(launch.runtime, 'validate_pair', return_value=record), \
                    patch.object(launch.audit, 'original_inventory', return_value=({'functions': []}, reference)):
                plan, receipt = launch.authenticate(*args)
                self.assertEqual(plan, b'ps2-data-vsync-v1\n1\n00100021 1 000000aa\n')
                self.assertEqual(receipt['library_sha256'], 'library')
                for groups in ([], ['code'], ['missing']):
                    with self.assertRaises(ValueError):
                        launch.authenticate(*args[:5], groups, runner)
                for field in ('generation', 'comparison_sha256'):
                    wrong = deepcopy(record)
                    wrong['inputs'][field] = 'wrong'
                    with patch.object(launch.runtime, 'validate_pair', return_value=wrong), self.assertRaises(ValueError):
                        launch.authenticate(*args)

    def test_combined_binding(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            elf = root / 'game.elf'
            elf.write_bytes(fixture())
            _, identity = launch.game_identity(elf)
            pair = root / 'pair'
            (pair / 'projected').mkdir(parents=True)
            (pair / 'runtime-pair.json').write_bytes(b'receipt')
            (pair / 'patched.elf').write_bytes(fixture())
            metadata = pair / 'projected' / 'ee_functions.json'
            metadata.write_text(json.dumps({'functions': []}), encoding='utf-8')
            projected_hash = launch.runtime.pub.digest(pair, 'projected/ee_functions.json')
            runner = root / 'runner'
            runner.write_bytes(b'runner')
            (root / (identity['crc'] + '.pnach')).write_text(
                '[data]\npatch=1,EE,00100021,byte,000000AA\n', encoding='utf-8')
            reference = {'generation': 'generation', 'comparison_sha256': 'comparison',
                         'metadata_sha256': 'metadata'}
            record = {'key': 'pair', 'inputs': {
                'projection': {'original_elf': identity, 'groups': ['code'],
                               'writes': [{'address': '0x00100004'}]},
                'generation': 'generation', 'comparison_sha256': 'comparison',
                'arms': {'original': {'metadata_sha256': 'metadata'},
                         'projected': {'metadata_sha256': projected_hash}}},
                'files': {'original/' + launch.runtime.pub.LIB: 'library',
                          'projected/' + launch.runtime.pub.LIB: 'candidate',
                          'projected/ee_functions.json': projected_hash,
                          'patched.elf': hashlib.sha256(fixture()).hexdigest(),
                          launch.runtime.PLAN: 'code-plan'}}
            args = (elf, pair, root, root, root, ['data'], runner, True)
            with patch.object(launch.runtime, 'validate_pair', return_value=record), \
                    patch.object(launch.audit, 'original_inventory', return_value=({'functions': []}, reference)):
                plan, receipt = launch.authenticate(*args)
                self.assertEqual(receipt['schema'], 'ps2-combined-vsync-launch-v1')
                self.assertEqual(receipt['executable_groups'], ['code'])
                self.assertEqual(receipt['executable_words'], 1)
                self.assertEqual(receipt['projected_library_sha256'], 'candidate')
                command = launch.command_for(runner, pair, root / 'plan', root, False, 42, True)
                self.assertIn(f'--patch-vsync-plan={pair / launch.runtime.PLAN}', command)
                self.assertIn(f'--patch-vsync-library={pair / "projected" / launch.runtime.pub.LIB}', command)
                rows = launch.audit.classify(fixture(), launch.select_groups(
                    launch.parse_pnach((root / (identity['crc'] + '.pnach')).read_bytes()), ['data']),
                    {'functions': []})
                owned = deepcopy(rows)
                owned[0]['instruction_owners']['0x00100020'] = ['candidate']
                with patch.object(launch.audit, 'classify', side_effect=[rows, owned]):
                    with self.assertRaises(ValueError):
                        launch.authenticate(*args)
                metadata.write_bytes(b'tampered')
                with self.assertRaises(ValueError):
                    launch.authenticate(*args)

    def test_explicit_pilot(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            args = (root, root, root, root, root, ['data'], root / 'runner', root, True, 42)
            plan = b'plan'
            receipt = {'schema': 'test'}
            with patch.object(launch, 'authenticate', return_value=(plan, receipt)), \
                    contextlib.redirect_stdout(io.StringIO()), patch.object(launch.subprocess, 'run') as run:
                self.assertEqual(launch.pilot(*args), 0)
                run.assert_not_called()

                def invoke(command, **kwargs):
                    self.assertEqual(Path(command[3].split('=', 1)[1]).read_bytes(), plan)
                    self.assertEqual(command[1:3], [str(root / 'original.elf'),
                                                   str(root / 'original' / launch.runtime.pub.LIB)])
                    self.assertIn('--gs-webgpu-window', command)
                    self.assertIn('--max-dispatches=42', command)
                    self.assertEqual(kwargs['env']['PS2_IDLE_SKIP'], '0')
                    self.assertEqual(kwargs['env']['PS2_PROFILE_HORIZON'], '0')
                    return launch.subprocess.CompletedProcess(command, 3)

                run.side_effect = invoke
                self.assertEqual(launch.pilot(*args, execute=True), 3)
                run.assert_called_once()
                self.assertFalse(Path(run.call_args.args[0][3].split('=', 1)[1]).exists())
                run.reset_mock()

                def optimized(command, **kwargs):
                    self.assertEqual(kwargs['env']['PS2_IDLE_SKIP'], '1')
                    self.assertEqual(kwargs['env']['PS2_PROFILE_HORIZON'], '1')
                    self.assertEqual(Path(command[3].split('=', 1)[1]).read_bytes(), plan)
                    return launch.subprocess.CompletedProcess(command, 0)

                run.side_effect = optimized
                self.assertEqual(launch.pilot(*args, execute=True, experimental_idle_skip=True,
                                              experimental_horizon=True), 0)
                run.assert_called_once()
                run.reset_mock()
                with patch.object(launch, 'authenticate', side_effect=[(plan, receipt), (b'changed', receipt)]):
                    with self.assertRaises(ValueError):
                        launch.pilot(*args, execute=True)
                run.assert_not_called()


if __name__ == '__main__':
    unittest.main()
