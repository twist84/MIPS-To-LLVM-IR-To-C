#!/usr/bin/env python3
"""Native timing-1 switch test with real translated original and patched code."""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def make_elf(path, increment, poll=False):
    image = bytearray(0x150)
    image[:7] = b'\x7fELF\x01\x01\x01'
    struct.pack_into('<HHIIIIIHHHHHH', image, 16, 2, 8, 1, 0x100008, 52, 0, 0, 52, 32, 1, 0, 0, 0)
    struct.pack_into('<IIIIIIII', image, 52, 1, 0x100, 0x100000, 0x100000, 0x50, 0x100, 5, 16)
    # Call once before the first field, then run a bounded long loop that
    # advances across two guest fields, and call the same native target again.
    words = {8: 0x0c040010, 12: 0, 16: 0x3c080040, 20: 0x3c090010,
             24: 0x2508ffff, 28: 0x1500fffe, 32: 0, 36: 0x0c040010, 40: 0,
             44: 0x02001021, 48: 8, 52: 0x8d230080, 64: 0x26100000 | increment, 68: 0x03e00008, 72: 0}
    if poll:
        # LUI t1; LW t0,0x80(t1); BEQ t0,zero,header; NOP.
        # First delivered VBlank writes the BSS flag via the data plan.
        words.update({16: 0x3c090010, 20: 0x8d280080, 24: 0x1100fffe,
                      28: 0, 32: 0})
    for offset, word in words.items():
        struct.pack_into('<I', image, 0x100 + offset, word)
    path.write_bytes(image)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--recomp', required=True, type=Path)
    parser.add_argument('--runner', required=True, type=Path)
    parser.add_argument('--source-root', required=True, type=Path)
    parser.add_argument('--tools', required=True, type=Path)
    args = parser.parse_args()
    env = {k: v for k, v in os.environ.items() if not k.startswith(('PS2_', 'EE_WEBGPU_'))}
    env.update(PS2_IDLE_SKIP='0', PS2_HOST_AUDIO='0', PS2_EE_DIRECT_DISPATCH='0', PS2_EE_SUCCESSOR_LINKS='0')
    def run(command, expected, *, settings=None):
        result = subprocess.run([str(x) for x in command], env=env if settings is None else settings,
                                capture_output=True, text=True, timeout=90)
        if result.returncode != expected:
            raise AssertionError(f'{command}: {result.returncode}\n{result.stdout}\n{result.stderr}')
        return result
    with tempfile.TemporaryDirectory(prefix='ee-vsync-patch-') as temp:
        root = Path(temp).resolve()
        libraries = {}
        suffix = '.dll' if sys.platform == 'win32' else '.so'
        for arm, increment in (('original', 1), ('patched', 2)):
            elf, ir, objects = root / f'{arm}.elf', root / f'{arm}-ir', root / f'{arm}-objects'
            library = root / (arm + suffix)
            make_elf(elf, increment)
            run([args.recomp, elf, ir], 0)
            run([sys.executable, args.tools / 'verify_ir.py', ir / '*.ll', f'--emit-dir={objects}',
                 '--emit-opt=0', '--jobs=1'], 0)
            run([sys.executable, args.tools / 'link_native_objects.py', ir / 'ee_functions.json', objects,
                 library, '--source-root', args.source_root, '--data-dispatch'], 0)
            libraries[arm] = library
        plan = root / 'patch-vsync.txt'
        plan.write_bytes(b'ps2-executable-vsync-v2\n1\n00100040 26100001 26100002 000000ff\n')
        original = [args.runner, root / 'original.elf', libraries['original']]
        candidate = [args.runner, root / 'patched.elf', libraries['patched']]
        options = ['--hle-startup', '--kseg-ram', '--sif-poll-limit=2048', '--loop-budget=1000000',
                   '--loop-yield-resumes=16', '--memcard-discard-writes']
        patch = [f'--patch-vsync-plan={plan}', f'--patch-vsync-library={libraries["patched"]}']
        def replay(name, command, expected, fields, extra=(), budget=2048, settings=None):
            report = root / f'{name}.json'
            result = run(command + options + [f'--max-dispatches={budget}', f'--report={report}', *extra],
                         3, settings=settings)
            state = json.loads(report.read_text(encoding='utf-8'))
            assert state['gpr_lo'][16] == expected and state['gs_fields_started'] == fields, (name, state)
            if fields == 2:
                assert state['gpr_lo'][2] == expected and state['final_pc'] == 0, (name, state)
            return result, state
        replay('original', original, 2, 2)
        replay('static', candidate, 4, 2)
        before, _ = replay('before-field', original, 1, 0, patch, budget=128)
        assert 'EE patch VSync summary: active=0 fields=0 words=1' in before.stdout
        for direct, links in (('0', '0'), ('1', '0'), ('1', '1')):
            result, _ = replay(f'vsync-{direct}-{links}', original, 3, 2, patch,
                               settings=dict(env, PS2_EE_DIRECT_DISPATCH=direct, PS2_EE_SUCCESSOR_LINKS=links))
            assert result.stdout.count('EE patch VSync: activated') == 1, result.stdout
            assert 'EE patch VSync summary: active=1 fields=2 words=1' in result.stdout, result.stdout
        for bad in (b'ps2-executable-vsync-v2\n1\n00100040 26100001 26100002 0000ff00\n',
                    b'ps2-executable-vsync-v1\n1\n00100040 26100009 26100002\n'):
            plan.write_bytes(bad)
            result = run(original + options + patch, 2)
            assert 'EE patch VSync plan rejected' in result.stderr, result.stderr
        plan.write_bytes(b'ps2-executable-vsync-v1\n1\n00100040 26100001 26100002\n')
        replay('legacy-v1', original, 3, 2, patch)
        run(original + options + [patch[0]], 2)
        run(original + options + [patch[0], f'--patch-vsync-library={libraries["original"]}'], 2)
        run(original + options + patch + [f'--hot-expand-dir={root}'], 2)
        data = root / 'data-vsync.txt'
        data.write_bytes(b'ps2-data-vsync-v1\n3\n00100080 1 00000078\n00100081 2 00003456\n00100083 1 00000012\n')
        data_option = [f'--patch-data-vsync-plan={data}']
        before, _ = replay('data-before-field', original, 1, 0, data_option, budget=128)
        assert 'EE data patch VSync summary: fields=0 writes=3' in before.stdout
        result, state = replay('data-vsync', original, 2, 2, data_option)
        assert state['gpr_lo'][3] == 0x12345678, state
        assert result.stdout.count('EE data patch VSync: activated') == 1, result.stdout
        assert 'EE data patch VSync summary: fields=2 writes=3' in result.stdout
        before, state = replay('combined-before-field', original, 1, 0, patch + data_option, budget=128)
        assert 'EE patch VSync summary: active=0 fields=0 words=1' in before.stdout
        assert 'EE data patch VSync summary: fields=0 writes=3' in before.stdout
        for direct, links in (('0', '0'), ('1', '0'), ('1', '1')):
            result, state = replay(f'combined-{direct}-{links}', original, 3, 2, patch + data_option,
                                   settings=dict(env, PS2_EE_DIRECT_DISPATCH=direct, PS2_EE_SUCCESSOR_LINKS=links))
            assert state['gpr_lo'][3] == 0x12345678, state
            assert result.stdout.count('EE patch VSync: activated') == 1, result.stdout
            assert result.stdout.count('EE data patch VSync: activated') == 1, result.stdout
            assert 'EE patch VSync summary: active=1 fields=2 words=1' in result.stdout
            assert 'EE data patch VSync summary: fields=2 writes=3' in result.stdout
        # A data-only schedule stops future writes without restoring RAM.
        # Wait for the first field to release a BSS flag, then make a legitimate
        # guest store and run long enough to cross two more fields.
        toggle_elf = root / 'ram-toggle.elf'
        make_elf(toggle_elf, 1)
        image = bytearray(toggle_elf.read_bytes())
        image[0x100:0x150] = bytes(0x50)
        for offset, word in {
            8: 0x3c090010, 12: 0x8d280080, 16: 0x1100fffe, 20: 0,
            24: 0x3c0a3456, 28: 0x354a789a, 32: 0xad2a0080,
            36: 0x3c080040, 40: 0x2508ffff, 44: 0x1500fffe, 48: 0,
            52: 8, 56: 0x8d230080,
        }.items():
            struct.pack_into('<I', image, 0x100 + offset, word)
        toggle_elf.write_bytes(image)
        toggle_ir, toggle_objects = root / 'ram-toggle-ir', root / 'ram-toggle-objects'
        toggle_library = root / ('ram-toggle' + suffix)
        run([args.recomp, toggle_elf, toggle_ir], 0)
        run([sys.executable, args.tools / 'verify_ir.py', toggle_ir / '*.ll',
             f'--emit-dir={toggle_objects}', '--emit-opt=0', '--jobs=1'], 0)
        run([sys.executable, args.tools / 'link_native_objects.py',
             toggle_ir / 'ee_functions.json', toggle_objects, toggle_library,
             '--source-root', args.source_root, '--data-dispatch'], 0)
        toggle_base = [args.runner, toggle_elf, toggle_library, *options,
                       *data_option, '--max-dispatches=4096']
        for fields, expected, active in (([2], 0x3456789a, 0),
                                         ([2, 3], 0x12345678, 1)):
            report = root / f'ram-toggle-{active}.json'
            result = run(toggle_base + [f'--patch-data-toggle-field={field}' for field in fields]
                         + [f'--report={report}'], 3)
            observed = json.loads(report.read_text(encoding='utf-8'))
            assert observed['final_pc'] == 0 and observed['gs_fields_started'] >= 3, observed
            assert observed['gpr_lo'][3] == expected, observed
            assert 'EE data patch toggle: field=2 active=0' in result.stdout, result.stdout
            assert ('EE data patch toggle: field=3 active=1' in result.stdout) == bool(active)
            assert (f'EE data patch toggle summary: completed={len(fields)} requested={len(fields)}'
                    in result.stdout), result.stdout
            writes = 1 if not active else observed['gs_fields_started'] - 1
            assert f'EE data patch VSync summary: fields={writes} writes=3' in result.stdout, result.stdout
        # Fixed executable generation continues applying during a RAM pause.
        result, observed = replay('combined-ram-paused', original, 3, 2,
                                  patch + data_option + ['--patch-data-toggle-field=2'])
        assert observed['gpr_lo'][3] == 0x12345678, observed
        assert 'EE patch VSync summary: active=1 fields=2 words=1' in result.stdout
        assert 'EE data patch VSync summary: fields=1 writes=3' in result.stdout
        for invalid in (['--patch-data-toggle-field=1'],
                        ['--patch-data-toggle-field=2', '--patch-data-toggle-field=2'],
                        ['--patch-data-toggle-field=3', '--patch-data-toggle-field=2'],
                        ['--patch-data-toggle-field=2', '--patch-jit-toggle-field=3']):
            run(toggle_base + invalid, 2)
        run(original + options + ['--patch-data-toggle-field=2'], 2)
        print('PASS: RAM VBlank pause/resume preserves guest stores and fixed executable activation')
        # Each invocation is a new process; a prior active session must not
        # change the ELF/library or the next session's initial RAM and counters.
        restart_settings = dict(env, PS2_EE_DIRECT_DISPATCH='1',
                                PS2_EE_SUCCESSOR_LINKS='1', PS2_EE_REUSE_EVENT_BUDGET='1')
        restarted, state = replay('combined-restarted', original, 3, 2, patch + data_option,
                                  settings=restart_settings)
        assert state['gpr_lo'][3] == 0x12345678, state
        assert restarted.stdout.count('EE patch VSync: activated') == 1
        assert restarted.stdout.count('EE data patch VSync: activated') == 1
        assert 'EE event budget offset reuse: 1' in restarted.stdout
        assert 'EE patch VSync summary: active=1 fields=2 words=1' in restarted.stdout
        assert 'EE data patch VSync summary: fields=2 writes=3' in restarted.stdout
        # Compare each independent opt-in with the same combined patched
        # workload. This fixture has a loop-carried counter (not eligible
        # for idle skipping); a positive polling-loop workload is separate.
        for idle, horizon in (('1', '0'), ('0', '1'), ('1', '1')):
            optimized, observed = replay(
                f'combined-optimized-{idle}-{horizon}', original, 3, 2,
                patch + data_option,
                settings=dict(restart_settings, PS2_IDLE_SKIP=idle, PS2_PROFILE_HORIZON=horizon))
            assert observed['gpr_lo'] == state['gpr_lo'], observed
            assert observed['final_pc'] == state['final_pc'], observed
            assert observed['gs_fields_started'] == state['gs_fields_started'], observed
            assert f'EE patch VSync optimization policy: idle_skip={idle} horizon={horizon}' in optimized.stdout
            assert optimized.stdout.count('EE patch VSync: activated') == 1
            assert optimized.stdout.count('EE data patch VSync: activated') == 1
            assert 'EE patch VSync summary: active=1 fields=2 words=1' in optimized.stdout
            assert 'EE data patch VSync summary: fields=2 writes=3' in optimized.stdout
        before, state = replay('restart-before-field', original, 1, 0, patch + data_option,
                               budget=128, settings=restart_settings)
        assert state['gpr_lo'][3] == 0, state
        assert 'EE patch VSync summary: active=0 fields=0 words=1' in before.stdout
        assert 'EE data patch VSync summary: fields=0 writes=3' in before.stdout
        clean, state = replay('restart-unpatched', original, 2, 2, settings=restart_settings)
        assert state['gpr_lo'][3] == 0, state
        assert 'EE patch VSync:' not in clean.stdout and 'EE data patch VSync:' not in clean.stdout
        run(original + options + data_option + [f'--hot-expand-dir={root}'], 2)
        data.write_bytes(b'ps2-data-vsync-v1\n1\n00100040 4 00000000\n')
        result = run(original + options + data_option, 2)
        assert 'EE data patch VSync plan rejected' in result.stderr
        result = run(original + options + patch + data_option, 2)
        assert 'EE data patch VSync plan rejected' in result.stderr
        assert 'EE patch VSync: activated' not in result.stdout
        assert 'EE data patch VSync: activated' not in result.stdout
        data.write_bytes(b'ps2-data-vsync-v1\n3\n00100080 1 00000078\n00100081 2 00003456\n00100083 1 00000012\n')
        recovered, state = replay('restart-after-rejection', original, 3, 2,
                                  patch + data_option, settings=restart_settings)
        assert state['gpr_lo'][3] == 0x12345678, state
        assert recovered.stdout.count('EE patch VSync: activated') == 1
        assert recovered.stdout.count('EE data patch VSync: activated') == 1
        assert 'EE patch VSync summary: active=1 fields=2 words=1' in recovered.stdout
        assert 'EE data patch VSync summary: fields=2 writes=3' in recovered.stdout
        # Positive idle-skip regression: a pure RAM poll exits when the
        # combined patch writes the flag on the first delivered field.
        # Compare the actual guest exit reason, not just terminal pixels.
        poll_libraries = {}
        for arm, increment in (('original', 1), ('patched', 2)):
            elf = root / f'poll-{arm}.elf'
            ir = root / f'poll-{arm}-ir'
            objects = root / f'poll-{arm}-objects'
            library = root / ('poll-' + arm + suffix)
            make_elf(elf, increment, poll=True)
            run([args.recomp, elf, ir], 0)
            run([sys.executable, args.tools / 'verify_ir.py', ir / '*.ll', f'--emit-dir={objects}',
                 '--emit-opt=0', '--jobs=1'], 0)
            run([sys.executable, args.tools / 'link_native_objects.py', ir / 'ee_functions.json', objects,
                 library, '--source-root', args.source_root, '--data-dispatch'], 0)
            poll_libraries[arm] = library
        poll_original = [args.runner, root / 'poll-original.elf', poll_libraries['original']]
        poll_patch = [patch[0], f'--patch-vsync-library={poll_libraries["patched"]}', *data_option, '--trace']
        reference, reference_state = replay('poll-control', poll_original, 3, 1, poll_patch,
                                            budget=4096, settings=restart_settings)
        accelerated, accelerated_state = replay(
            'poll-idle', poll_original, 3, 1, poll_patch, budget=4096,
            settings=dict(restart_settings, PS2_IDLE_SKIP='1'))
        for key in ('gpr_lo', 'final_pc', 'dispatches', 'history', 'scheduler_yields',
                    'guest_instruction_attempts', 'reference_instruction_slots', 'ee_cycles'):
            assert reference_state[key] == accelerated_state[key], (key, reference_state, accelerated_state)
        assert accelerated_state['gpr_lo'][3] == 0x12345678
        traces = lambda result: [line for line in result.stdout.splitlines() if line.startswith('dispatch=')]
        assert traces(reference) and traces(reference) == traces(accelerated)
        import re
        idle_counts = re.search(r'EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)',
                                accelerated.stderr)
        assert idle_counts and int(idle_counts[1]) > 0 and int(idle_counts[2]) > 0 and int(idle_counts[3]) == 0
    print('EE executable VSync native transition passed')


if __name__ == '__main__':
    main()
