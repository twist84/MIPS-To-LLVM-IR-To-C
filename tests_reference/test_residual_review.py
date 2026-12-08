"""Synthetic residual classification and provenance refusal contracts."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile


def make_elf(path):
    image = bytearray(0x200)
    image[:16] = b'\x7fELF\x01\x01\x01' + bytes(9)
    struct.pack_into('<HHIIIIIHHHHHH', image, 16,
                     2, 8, 1, 0x00100008, 52, 0, 0, 52, 32, 1, 0, 0, 0)
    struct.pack_into('<IIIIIIII', image, 52,
                     1, 0x100, 0x00100000, 0x00100000, 0x100, 0x100, 5, 16)
    for offset, word in ((0x108, 0x0c040010), (0x110, 0x03e00008),
                         (0x140, 0x24020007), (0x144, 0x03e00008)):
        struct.pack_into('<I', image, offset, word)
    path.write_bytes(image)
    fingerprint = 14695981039346656037
    for byte in image:
        fingerprint = ((fingerprint ^ byte) * 1099511628211) & 0xffffffffffffffff
    return f'EEIDXC02\t{fingerprint:016x}\n'


def run(tool):
    with tempfile.TemporaryDirectory(prefix='ee-residual-test-') as directory:
        root = Path(directory)
        elf, inventory = root / 'synthetic.elf', root / 'inventory.tsv'
        header = make_elf(elf)
        command = [tool, str(elf), str(inventory)]
        for contents, expected in (
                (header + '0x00100008\telf_entry\n0x00100040\tdirect_call\n',
                 {'production_only': 1, 'production_only_mapped': 1,
                  'production_selector_recognized': 1, 'production_flow_return_candidate': 1,
                  'reference_only_retained': 0}),
                (header, {'reference_only_retained': 1, 'other_retained': 1,
                          'other_evidence_entry': 1, 'other_flow_return_candidate': 1,
                          'production_only': 0})):
            inventory.write_bytes(contents.encode('ascii'))
            result = subprocess.run(command, capture_output=True, check=True, text=True)
            actual = dict((key, int(value)) for key, value in
                          (line.split('=') for line in result.stdout.splitlines()))
            if any(actual.get(key, 0) != value for key, value in expected.items()):
                raise ValueError(f'Synthetic residual mismatch: {actual}; expected {expected}')
        for contents in ('EEIDXC02\t0000000000000001\n',
                         header + '0x00100008\telf_entry\n0x00100008\tdirect_call\n'):
            inventory.write_bytes(contents.encode('ascii'))
            rejected = subprocess.run(command, capture_output=True, check=False)
            if rejected.returncode == 0 or rejected.stdout:
                raise ValueError('Invalid provenance accepted')
    print('residual_review_cases=4 failures=0')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reviewer', required=True)
    run(parser.parse_args().reviewer)
