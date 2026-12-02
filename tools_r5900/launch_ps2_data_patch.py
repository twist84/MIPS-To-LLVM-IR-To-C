#!/usr/bin/env python3
"""Explicit authenticated RAM-only PNACH pilot; normal launcher is unchanged."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import audit_ps2_patch_spans as audit
import prepare_ps2_patch_runtime as runtime
from r5900_layout import game_identity
from common.ps2_patches import discover_pnach, parse_pnach, select_groups


def authenticate(elf, pair, pair_patches, generation, data_patches, groups, runner):
    if not groups:
        raise ValueError('explicit data group selection is required')
    _, identity = game_identity(elf)
    data = elf.read_bytes()
    source = discover_pnach(data_patches, identity['crc'])
    if source is None:
        raise ValueError('no CRC-matched data PNACH')
    raw = source.read_bytes()
    selected = parse_pnach(raw)
    record = runtime.validate_pair(pair, elf, pair_patches)
    metadata, reference = audit.original_inventory(generation, identity)
    inputs = record['inputs']
    if (inputs['projection']['original_elf'] != identity or
            inputs['generation'] != reference['generation'] or
            inputs['comparison_sha256'] != reference['comparison_sha256'] or
            inputs['arms']['original']['metadata_sha256'] != reference['metadata_sha256']):
        raise ValueError('runtime library and original ownership inventory differ')
    rows = audit.classify(data, select_groups(selected, groups), metadata)
    plan = audit.data_plan_bytes(rows)
    if (game_identity(elf)[1] != identity or elf.read_bytes() != data or
            source.read_bytes() != raw):
        raise ValueError('patch inputs changed during authentication')
    receipt = {'schema': 'ps2-data-vsync-launch-v1', 'original_elf': identity,
               'pair': record['key'], 'pair_receipt_sha256': runtime.pub.digest(pair, 'runtime-pair.json'),
               'ownership': reference, 'patch_sha256': selected.sha256, 'groups': list(groups),
               'writes': len(rows), 'plan_sha256': hashlib.sha256(plan).hexdigest(),
               'library_sha256': record['files']['original/' + runtime.pub.LIB],
               'runner_sha256': runtime.ir.digest(runner)}
    return plan, receipt


def command_for(runner, pair, plan, disc, window, max_dispatches):
    if not 1 <= max_dispatches <= 4294967295:
        raise ValueError('invalid dispatch limit')
    command = [str(runner), str(pair / 'original.elf'),
               str(pair / 'original' / runtime.pub.LIB),
               f'--patch-data-vsync-plan={plan}', f'--disc-folder={disc}',
               '--hle-startup', '--kseg-ram', '--sif-poll-limit=2048',
               '--loop-budget=1000000', '--loop-yield-resumes=16',
               '--memcard-discard-writes', '--speed-percent=0',
               f'--max-dispatches={max_dispatches}']
    if window:
        command.append('--gs-webgpu-window')
    return command


def pilot(elf, pair, pair_patches, generation, data_patches, groups, runner,
          disc, window, max_dispatches, execute=False):
    args = (elf, pair, pair_patches, generation, data_patches, groups, runner)
    plan, receipt = authenticate(*args)
    print(json.dumps(dict(receipt, explicit_pilot=execute, runtime_launch_allowed=False), indent=2), flush=True)
    if not execute:
        return 0
    # Re-derive the plan rather than trusting a loose file provided by the caller.
    # No existing cache, ELF, native library or user PNACH is modified.
    with tempfile.TemporaryDirectory(prefix='ps2-data-vsync-') as temp:
        plan_path = Path(temp) / 'data-vsync.txt'
        plan_path.write_bytes(plan)
        if authenticate(*args) != (plan, receipt) or plan_path.read_bytes() != plan:
            raise ValueError('runtime launch inputs changed')
        env = dict(os.environ, PS2_IDLE_SKIP='0', PS2_PROFILE_HORIZON='0')
        command = command_for(runner, pair, plan_path, disc, window, max_dispatches)
        return subprocess.run(command, env=env, check=False).returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    for name in ('pair', 'pair-patch-dir', 'generation', 'data-patch-dir', 'runner', 'disc-folder'):
        parser.add_argument('--' + name, required=True, type=Path)
    parser.add_argument('--group', action='append', required=True)
    parser.add_argument('--window', action='store_true')
    parser.add_argument('--max-dispatches', type=int, default=4294967295)
    parser.add_argument('--run', action='store_true', help='Explicitly execute the authenticated pilot')
    args = parser.parse_args()
    try:
        paths = [p.resolve(strict=True) for p in (args.elf, args.pair, args.pair_patch_dir,
                                                args.generation, args.data_patch_dir, args.runner, args.disc_folder)]
        elf, pair, pair_patches, generation, data_patches, runner, disc = paths
        if not runner.is_file() or not disc.is_dir():
            raise ValueError('runner and disc folder required')
        if not 1 <= args.max_dispatches <= 4294967295:
            raise ValueError('invalid dispatch limit')
        return pilot(elf, pair, pair_patches, generation, data_patches, args.group,
                     runner, disc, args.window, args.max_dispatches, args.run)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f'Data VSync pilot refused: {error}\n')


if __name__ == '__main__':
    raise SystemExit(main())
