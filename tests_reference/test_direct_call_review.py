"""Synthetic decoded-prefix contracts; deliberately not production cache validation."""
import argparse
from pathlib import Path
import struct
import sys
import subprocess
import tempfile

import review_direct_calls as review

BASE = 0x00100000
CALLER = BASE + 8
TARGET = BASE + 0x40
JAL = 0x0c040010


def make_elf(path):
    image = bytearray(0x250)
    image[:16] = b'\x7fELF\x01\x01\x01' + bytes(9)
    struct.pack_into('<HHIIIIIHHHHHH', image, 16,
                     2, 8, 1, CALLER, 52, 0x200, 0, 52, 32, 1, 40, 2, 0)
    struct.pack_into('<IIIIIIII', image, 52,
                     1, 0x100, BASE, BASE, 0x100, 0x100, 5, 16)
    struct.pack_into('<IIIIIIIIII', image, 0x228,
                     0, 1, 6, BASE, 0x100, 0x100, 0, 0, 4, 0)
    for offset, word in ((0x108, JAL), (0x110, 0x03e00008),
                         (0x140, 0x24020007), (0x144, 0x03e00008)):
        struct.pack_into('<I', image, offset, word)
    path.write_bytes(image)
    fingerprint = 14695981039346656037
    for byte in image:
        fingerprint = ((fingerprint ^ byte) * 1099511628211) & 0xffffffffffffffff
    return fingerprint


def snapshot(fingerprint, instructions, entries=(CALLER,)):
    return (struct.pack('<8sQ5I', b'EEIDXC02', fingerprint, len(instructions), len(entries), 0, 0, 0)
            + b''.join(struct.pack('<II', *record) for record in instructions)
            + b''.join(struct.pack('<I', entry) for entry in entries))


def run(tool):
    with tempfile.TemporaryDirectory(prefix='ee-call-review-test-') as directory:
        root = Path(directory)
        elf, cache, inventory = root / 'synthetic.elf', root / 'cache.bin', root / 'inventory.tsv'
        fingerprint = make_elf(elf)
        header = f'EEIDXC02\t{fingerprint:016x}\n'
        inventory.write_bytes((header + f'0x{CALLER:08x}\telf_entry\n').encode('ascii'))
        command = [tool, str(elf), str(cache), str(inventory)]
        for instructions, site, target, source in (
                ([(TARGET, 0x24020007)], 'site_absent_isolated', 'target_decoded', 'target_no_decoded_source'),
                ([(CALLER + 4, 0)], 'site_absent_adjacent', 'target_not_decoded', 'target_no_decoded_source'),
                ([(CALLER, JAL)], 'site_decoded_same_word', 'target_not_decoded', 'target_has_decoded_source'),
                ([(CALLER, 0)], 'site_decoded_different_word', 'target_not_decoded', 'target_has_decoded_source')):
            cache.write_bytes(snapshot(fingerprint, instructions))
            result = subprocess.run(command, capture_output=True, check=True, text=True)
            actual = dict((key, int(value)) for key, value in
                          (line.split('=') for line in result.stdout.splitlines()))
            expected = {'targets': 1, 'site_observations': 1, site: 1, target: 1, source: 1}
            if actual != expected:
                raise ValueError(f'Synthetic call review mismatch: {actual}; expected {expected}')
        valid = snapshot(fingerprint, [(TARGET, 0x24020007)])
        for data in (valid[:-1], snapshot(fingerprint ^ 1, []),
                     snapshot(fingerprint, [(TARGET, 0), (TARGET, 0)]),
                     snapshot(fingerprint, [], (TARGET,))):
            cache.write_bytes(data)
            rejected = subprocess.run(command, capture_output=True, check=False)
            if rejected.returncode == 0 or rejected.stdout:
                raise ValueError('Invalid snapshot prefix accepted')
        cache.write_bytes(valid)
        mock = root / 'audit.py'
        mock.write_text("print('{\"source\":\"EEIDXC02\",\"entry_sources\":{\"0x00100008\":[\"elf_entry\"]}}')\n", encoding='utf-8')
        result = review.review(elf, cache, [sys.executable, str(mock)], [tool])
        if result['targets'] != 1 or result['site_absent_isolated'] != 1:
            raise ValueError('Adapter result mismatch')
        mock.write_text('import sys\nsys.exit(1)\n', encoding='utf-8')
        try:
            review.review(elf, cache, [sys.executable, str(mock)], ['not-a-reviewer'])
        except ValueError as error:
            if str(error) != 'Production audit failed':
                raise
        else:
            raise ValueError('Audit failure accepted')
        for invalid in (b'targets=1\n', b'targets=0\nprivate_path=1\n',
                        b'targets=0\ntargets=0\n'):
            try:
                review.read_counts(invalid)
            except ValueError:
                continue
            raise ValueError('Invalid aggregate accepted')
    print('direct_call_review_cases=13 failures=0')


def run_membership(tool):
    with tempfile.TemporaryDirectory(prefix='ee-membership-test-') as directory:
        root = Path(directory)
        elf, cache, inventory = root / 'synthetic.elf', root / 'cache.bin', root / 'inventory.tsv'
        make_elf(elf)
        image = bytearray(elf.read_bytes())
        image[0x100:0x200] = bytes(0x100)
        for offset, words in (
                (0x108, (0x03e00008, 0)),
                (0x138, (0x03e00008, 0)),
                (0x140, (0x24020007, 0x03e00008, 0)),
                (0x160, (0x27bdfff0, 0xafbf000c, 0x03e00008, 0x27bd0010)),
                (0x180, (0x3c040010, 0x3c050010, 0x24840040, 0x24a50040,
                         0x24060001, 0x08040010, 0x24070001))):
            for index, word in enumerate(words):
                struct.pack_into('<I', image, offset + 4 * index, word)

        def stage(mixed, entries, instructions):
            data = bytearray(image)
            if mixed:
                struct.pack_into('<I', data, 0x230, 7)
                struct.pack_into('<I', data, 0x1d0, BASE + 0x60)
            elf.write_bytes(data)
            fingerprint = 14695981039346656037
            for byte in data:
                fingerprint = ((fingerprint ^ byte) * 1099511628211) & 0xffffffffffffffff
            inventory.write_bytes((f'EEIDXC02\t{fingerprint:016x}\n' + ''.join(
                f'0x{entry:08x}\telf_entry\n' for entry in entries)).encode('ascii'))
            cache.write_bytes(snapshot(fingerprint, [(pc, struct.unpack_from(
                '<I', data, 0x100 + pc - BASE)[0]) for pc in instructions], entries))

        pcs = [BASE + offset for offset in (0x40, 0x64, 0x80, 0x84)]
        command = [tool, str(elf), str(cache), str(inventory), '--residual-membership']
        expected = {'targets': 3, 'frame_plain_total': 1, 'frame_plain_absent_adjacent_return_candidate': 1,
                    'leaf_plain_total': 1, 'leaf_plain_decoded_isolated_return_candidate': 1,
                    'tail_plain_total': 1, 'tail_plain_decoded_adjacent_return_candidate': 1}
        for mixed, entries, instructions, wanted in (
                (False, (CALLER,), pcs, expected),
                (False, (CALLER,), [pc for pc in pcs if pc != BASE + 0x64],
                 {('frame_plain_absent_isolated_return_candidate' if key ==
                   'frame_plain_absent_adjacent_return_candidate' else key): value
                  for key, value in expected.items()}),
                (True, (CALLER,), pcs, {key.replace('frame_plain', 'frame_pointer'): value
                                       for key, value in expected.items()}),
                (False, (CALLER, BASE + 0x60), pcs,
                 {key: 2 if key == 'targets' else value for key, value in expected.items()
                  if not key.startswith('frame_')})):
            stage(mixed, entries, instructions)
            actual = review.read_membership_counts(subprocess.run(
                command, capture_output=True, check=True).stdout)
            if actual != wanted:
                raise ValueError(f'Membership partition mismatch: {actual}; expected {wanted}')
        stage(False, (CALLER,), pcs)
        mock = root / 'audit.py'
        mock.write_text("print('{\"source\":\"EEIDXC02\",\"entry_sources\":{\"0x00100008\":[\"elf_entry\"]}}')\n",
                        encoding='utf-8')
        if review.review(elf, cache, [sys.executable, str(mock)], [tool], membership=True) != expected:
            raise ValueError('Membership adapter mismatch')
        cache.write_bytes(cache.read_bytes()[:-1])
        refused = subprocess.run(command, capture_output=True, check=False)
        if refused.returncode == 0 or refused.stdout:
            raise ValueError('Truncated membership prefix accepted')
        for invalid in (b'targets=1\n', b'targets=0\nprivate_address=1\n',
                        b'targets=1\nframe_plain_total=1\n', b'targets=0\ntargets=0\n'):
            try:
                review.read_membership_counts(invalid)
            except ValueError:
                continue
            raise ValueError('Invalid membership aggregate accepted')
    print('decoded_residual_membership_cases=10 failures=0')


def run_pointer_membership(tool):
    subprocess.run([tool, '--pointer-membership-contract'], check=True)
    with tempfile.TemporaryDirectory(prefix='ee-pointer-membership-') as directory:
        root = Path(directory)
        elf, cache, inventory = root / 'synthetic.elf', root / 'cache.bin', root / 'inventory.tsv'
        fingerprint = make_elf(elf)
        inventory.write_bytes(f'EEIDXC02\t{fingerprint:016x}\n0x{CALLER:08x}\telf_entry\n'.encode('ascii'))
        cache.write_bytes(snapshot(fingerprint, [(TARGET, 0x24020007)]))
        command = [tool, str(elf), str(cache), str(inventory), '--pointer-membership']
        expected = {'targets': 0}
        if review.read_pointer_counts(subprocess.run(command, capture_output=True, check=True).stdout) != expected:
            raise ValueError('Unexpected synthetic pointer-only candidate')
        mock = root / 'audit.py'
        mock.write_text("print('{\"source\":\"EEIDXC02\",\"entry_sources\":{\"0x00100008\":[\"elf_entry\"]}}')\n",
                        encoding='utf-8')
        if review.review(elf, cache, [sys.executable, str(mock)], [tool], pointer_membership=True) != expected:
            raise ValueError('Pointer membership adapter mismatch')
        cache.write_bytes(cache.read_bytes()[:-1])
        refused = subprocess.run(command, capture_output=True, check=False)
        if refused.returncode == 0 or refused.stdout:
            raise ValueError('Truncated pointer membership prefix accepted')
    valid = b'targets=1\nmixed_array_family_total=1\nmixed_array_family_decoded_adjacent_return_candidate=1\n'
    if review.read_pointer_counts(valid)['targets'] != 1:
        raise ValueError('Valid pointer partition refused')
    for invalid in (b'targets=1\n', b'targets=0\nprivate_address=1\n',
                    b'targets=1\nmixed_array_family_total=1\n', b'targets=0\ntargets=0\n'):
        try:
            review.read_pointer_counts(invalid)
        except ValueError:
            continue
        raise ValueError('Invalid pointer membership aggregate accepted')
    print('pointer_membership_cases=9 partition_cells=192 exclusion_controls=4 failures=0')


def run_production_membership(tool):
    with tempfile.TemporaryDirectory(prefix='ee-production-membership-') as directory:
        root = Path(directory)
        elf, cache, inventory = root / 'synthetic.elf', root / 'cache.bin', root / 'inventory.tsv'
        command = [tool, str(elf), str(cache), str(inventory), '--production-membership']
        names = ('none', 'word', 'addiu', 'word_addiu', 'ori', 'word_ori', 'addiu_ori', 'word_addiu_ori')
        for mask, name in enumerate(names):
            image = bytearray(0x200)
            image[:16] = b'\x7fELF\x01\x01\x01' + bytes(9)
            struct.pack_into('<HHIIIIIHHHHHH', image, 16, 2, 8, 1, CALLER, 52, 0, 0,
                             52, 32, 1, 0, 0, 0)
            struct.pack_into('<IIIIIIII', image, 52, 1, 0x100, BASE, BASE, 0x100, 0x100, 5, 16)
            for offset, word in ((0x108, 0x03e00008), (0x140, 0x24020007), (0x144, 0x03e00008),
                                 (0x180, TARGET if mask & 1 else 0), (0x188, 0x3c040010),
                                 (0x18c, 0x24840040 if mask & 2 else 0),
                                 (0x190, 0x34840040 if mask & 4 else 0)):
                struct.pack_into('<I', image, offset, word)
            elf.write_bytes(image)
            fingerprint = 14695981039346656037
            for byte in image:
                fingerprint = ((fingerprint ^ byte) * 1099511628211) & 0xffffffffffffffff
            for decoded in (False, True):
                for taken in (False, True):
                    label = 'address_taken_heuristic' if taken else 'direct_call'
                    inventory.write_bytes((f'EEIDXC02\t{fingerprint:016x}\n'
                                           f'0x{CALLER:08x}\telf_entry\n'
                                           f'0x{TARGET:08x}\t{label}\n').encode('ascii'))
                    instructions = [(TARGET, 0x24020007)] if decoded else []
                    cache.write_bytes(snapshot(fingerprint, instructions, (CALLER, TARGET)))
                    group = ('address_taken_' if taken else 'other_') + name
                    expected = {'targets': 1, group + '_total': 1,
                                group + ('_decoded' if decoded else '_absent'): 1}
                    actual = review.read_production_counts(subprocess.run(
                        command, capture_output=True, check=True).stdout)
                    if actual != expected:
                        raise ValueError(f'Production residual mismatch: {actual}; expected {expected}')
        mock = root / 'audit.py'
        mock.write_text("print('{\"source\":\"EEIDXC02\",\"entry_sources\":{\"0x00100008\":[\"elf_entry\"],"
                        "\"0x00100040\":[\"address_taken_heuristic\"]}}')\n", encoding='utf-8')
        if review.review(elf, cache, [sys.executable, str(mock)], [tool],
                         production_membership=True) != expected:
            raise ValueError('Production membership adapter mismatch')
        cache.write_bytes(cache.read_bytes()[:-1])
        refused = subprocess.run(command, capture_output=True, check=False)
        if refused.returncode == 0 or refused.stdout:
            raise ValueError('Truncated production membership prefix accepted')
    for invalid in (b'targets=1\n', b'targets=0\nprivate_address=1\n',
                    b'targets=1\naddress_taken_word_total=1\n', b'targets=0\ntargets=0\n'):
        try:
            review.read_production_counts(invalid)
        except ValueError:
            continue
        raise ValueError('Invalid production residual aggregate accepted')
    print('production_residual_cases=38 failures=0')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reviewer', required=True)
    args = parser.parse_args()
    run(args.reviewer)
    run_membership(args.reviewer)
    run_pointer_membership(args.reviewer)
    run_production_membership(args.reviewer)
