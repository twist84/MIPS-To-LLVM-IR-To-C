"""Stage explicitly selected local ZIP members without extracting other files."""
from pathlib import Path
import zipfile

import reconcile_discovery as rd


def stage(archive, rows, directory):
    directory.mkdir()
    selected = [row['elf'] for row in rows.values()]
    if len(set(selected)) != len(selected):
        raise ValueError('Repeated archive member')
    staged = {}
    with zipfile.ZipFile(archive) as source:
        members = {}
        for info in source.infolist():
            if info.filename in selected:
                if info.filename in members:
                    raise ValueError('Ambiguous archive member')
                members[info.filename] = info
        for key, row in rows.items():
            info = members.get(row['elf'])
            if info is None or info.is_dir() or not 52 <= info.file_size <= rd.MAX_ELF:
                raise ValueError('Missing or invalid archive ELF member')
            target = directory / f'{key}.elf'
            with source.open(info) as stream, target.open('xb') as output:
                header = stream.read(52)
                if (len(header) != 52 or header[:7] != b'\x7fELF\x01\x01\x01'
                        or header[16:20] != b'\x02\x00\x08\x00'):
                    raise ValueError('Expected little-endian ELF32 MIPS executable')
                output.write(header)
                total = len(header)
                while chunk := stream.read(1024 * 1024):
                    total += len(chunk)
                    if total > info.file_size:
                        raise ValueError('Archive ELF size mismatch')
                    output.write(chunk)
                if total != info.file_size:
                    raise ValueError('Archive ELF size mismatch')
            staged[key] = {**row, 'elf': target}
    rd.preflight(staged)
    return staged
