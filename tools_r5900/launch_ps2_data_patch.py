#!/usr/bin/env python3
"""Explicit authenticated RAM-only or combined PNACH pilot; normal launcher is unchanged."""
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


def authenticate(elf, pair, pair_patches, generation, data_patches, groups, runner, combined=False,
                 *, pair_validator=None):
    if not groups:
        raise ValueError('explicit data group selection is required')
    _, identity = game_identity(elf)
    data = elf.read_bytes()
    source = discover_pnach(data_patches, identity['crc'])
    if source is None:
        raise ValueError('no CRC-matched data PNACH')
    raw = source.read_bytes()
    selected = parse_pnach(raw)
    # The normal launcher always uses current-source admission. Only an
    # explicit research caller can supply an independent retained-pair validator.
    record = (runtime.validate_pair(pair, elf, pair_patches, runtime=True)
              if pair_validator is None else pair_validator(pair, elf, pair_patches))
    metadata, reference = audit.original_inventory(generation, identity)
    inputs = record['inputs']
    if (inputs['projection']['original_elf'] != identity or
            inputs['generation'] != reference['generation'] or
            inputs['comparison_sha256'] != reference['comparison_sha256'] or
            inputs['arms']['original']['metadata_sha256'] != reference['metadata_sha256']):
        raise ValueError('runtime library and original ownership inventory differ')
    writes = select_groups(selected, groups)
    rows = audit.classify(data, writes, metadata)
    plan = audit.data_plan_bytes(rows)
    executable = {}
    if combined:
        # The projected arm can discover additional native owners. Require
        # RAM-only classification against both verified native inventories.
        projected_path = pair / 'projected' / 'ee_functions.json'
        projected_data = (pair / 'patched.elf').read_bytes()
        projected_hash = runtime.pub.digest(pair, 'projected/ee_functions.json')
        if (projected_hash != inputs['arms']['projected']['metadata_sha256'] or
                projected_hash != record['files']['projected/ee_functions.json'] or
                hashlib.sha256(projected_data).hexdigest() != record['files']['patched.elf']):
            raise ValueError('projected native ownership or ELF mismatch')
        projected_metadata = runtime.ir.read_json(projected_path)
        if audit.data_plan_bytes(audit.classify(projected_data, writes, projected_metadata)) != plan:
            raise ValueError('original/projected data plan mismatch')
        code_words = {int(row['address'], 0) for row in inputs['projection']['writes']}
        if any(pc in code_words for write in writes for pc in audit.touched_words(write)):
            raise ValueError('data overlaps an executable word')
        executable = {'executable_groups': inputs['projection']['groups'],
                      'executable_words': len(code_words),
                      'executable_plan_sha256': record['files'][runtime.PLAN],
                      'projected_library_sha256': record['files']['projected/' + runtime.pub.LIB],
                      'projected_metadata_sha256': projected_hash}

    if (game_identity(elf)[1] != identity or elf.read_bytes() != data or
            source.read_bytes() != raw):
        raise ValueError('patch inputs changed during authentication')
    receipt = {'schema': 'ps2-combined-vsync-launch-v1' if combined else 'ps2-data-vsync-launch-v1',
               'original_elf': identity,
               'pair': record['key'], 'pair_receipt_sha256': runtime.pub.digest(pair, 'runtime-pair.json'),
               'ownership': reference, 'patch_sha256': selected.sha256, 'groups': list(groups),
               'writes': len(rows), 'plan_sha256': hashlib.sha256(plan).hexdigest(),
               'library_sha256': record['files']['original/' + runtime.pub.LIB],
               'runner_sha256': runtime.ir.digest(runner), **executable}
    return plan, receipt


def command_for(runner, pair, plan, disc, window, max_dispatches, combined=False):
    if not 1 <= max_dispatches <= 4294967295:
        raise ValueError('invalid dispatch limit')
    command = [str(runner), str(pair / 'original.elf'),
               str(pair / 'original' / runtime.pub.LIB),
               f'--patch-data-vsync-plan={plan}', f'--disc-folder={disc}',
               '--hle-startup', '--kseg-ram', '--sif-poll-limit=2048',
               '--loop-budget=1000000', '--loop-yield-resumes=16',
               '--memcard-discard-writes', '--speed-percent=0',
               f'--max-dispatches={max_dispatches}']
    if combined:
        command.extend([f'--patch-vsync-plan={pair / runtime.PLAN}',
                        f'--patch-vsync-library={pair / "projected" / runtime.pub.LIB}'])
    if window:
        command.append('--gs-webgpu-window')
    return command


def pilot(elf, pair, pair_patches, generation, data_patches, groups, runner,
          disc, window, max_dispatches, execute=False, combined=False,
          experimental_idle_skip=False, experimental_horizon=False):
    args = (elf, pair, pair_patches, generation, data_patches, groups, runner, combined)
    plan, receipt = authenticate(*args)
    optimization = {'idle_skip': bool(experimental_idle_skip), 'horizon': bool(experimental_horizon)}
    print(json.dumps(dict(receipt, explicit_pilot=execute, runtime_launch_allowed=False,
                          experimental_optimization=optimization), indent=2), flush=True)
    if not execute:
        return 0
    # Re-derive the plan rather than trusting a loose file provided by the caller.
    # No existing cache, ELF, native library or user PNACH is modified.
    with tempfile.TemporaryDirectory(prefix='ps2-data-vsync-') as temp:
        plan_path = Path(temp) / 'data-vsync.txt'
        plan_path.write_bytes(plan)
        if authenticate(*args) != (plan, receipt) or plan_path.read_bytes() != plan:
            raise ValueError('runtime launch inputs changed')
        env = dict(os.environ, PS2_IDLE_SKIP=str(int(experimental_idle_skip)),
                   PS2_PROFILE_HORIZON=str(int(experimental_horizon)))
        command = command_for(runner, pair, plan_path, disc, window, max_dispatches, combined)
        return subprocess.run(command, env=env, check=False).returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    for name in ('pair', 'pair-patch-dir', 'generation', 'data-patch-dir', 'runner', 'disc-folder'):
        parser.add_argument('--' + name, required=True, type=Path)
    parser.add_argument('--group', action='append', required=True)
    parser.add_argument('--window', action='store_true')
    parser.add_argument('--combined', action='store_true', help='Also activate the authenticated executable pair at VBlank')
    parser.add_argument('--experimental-idle-skip', action='store_true',
                        help='Opt in to patch-aware unchanged-loop skipping for validation')
    parser.add_argument('--experimental-horizon', action='store_true',
                        help='Opt in to patch-aware ALU horizon diagnostics for validation')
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
                     runner, disc, args.window, args.max_dispatches, args.run, args.combined,
                     args.experimental_idle_skip, args.experimental_horizon)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f'Data VSync pilot refused: {error}\n')


if __name__ == '__main__':
    raise SystemExit(main())
