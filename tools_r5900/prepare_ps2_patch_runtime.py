#!/usr/bin/env python3
"""Prepare an isolated original/patched native pair for a timing-1 runtime pilot.

This is preparation only: no runner launch or runtime memory writes.
"""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import publish_ps2_patch_cache as pub
import shared_ee_ir as ir
from r5900_layout import GENERATED_DIR, RUNTIME_DIR
from refresh_ps2_patch_ir import digest_json

SCHEMA = 'ps2-native-vsync-pair-v1'
PLAN = 'patch-vsync.txt'
FILES = ('original.elf', 'patched.elf', 'projection.json', PLAN,
         *(f'{arm}/{name}' for arm in ('original', 'projected')
           for name in ('ee_functions.json', pub.LIB, pub.LIB + '.link.json')))


def plan_bytes(projection):
    """Only verified executable, file-backed, timing-1 word writes for now."""
    typed = projection.get('schema') == 'ps2-static-patch-projection-v2'
    writes = projection['writes']
    spans = projection['executable_spans'] if typed else []
    if typed and (len(spans) != len(writes) or
                  [span['address'] for span in spans] != [row['address'] for row in writes]):
        raise ValueError('typed executable span mismatch')
    if not 0 < len(writes) <= 4096:
        raise ValueError('unsupported runtime patch count')
    rows, addresses = [], set()
    for index, row in enumerate(writes):
        addr, old, new = (int(row[key], 0) for key in ('address', 'old_word', 'new_word'))
        if (row['timing'] != 1 or row['executable'] is not True or row['status'] != 'file_backed' or
                addr in addresses or not 0 <= addr <= 0x01fffffc or addr % 4 or
                not 0 <= old <= 0xffffffff or not 0 <= new <= 0xffffffff):
            raise ValueError('runtime pilot requires unique executable timing-1 EE words')
        addresses.add(addr)
        mask = int(spans[index]['byte_mask'], 0) if typed else 0xffffffff
        if (not 0 < mask <= 0xffffffff or (old ^ new) & ~mask or
                any((mask >> shift) & 0xff not in (0, 0xff) for shift in range(0, 32, 8))):
            raise ValueError('invalid executable byte mask')
        rows.append(f'{addr:08x} {old:08x} {new:08x}' + (f' {mask:08x}' if typed else ''))
    version = 'v2' if typed else 'v1'
    return (f'ps2-executable-vsync-{version}\n' + str(len(rows)) + '\n' + '\n'.join(rows) + '\n').encode('ascii')


def validate_link(directory, inputs, arm):
    library = directory / pub.LIB
    link = ir.read_json(directory / (pub.LIB + '.link.json'))
    row = inputs['arms'][arm]
    if (link['complete'] is not True or link['backend'] != 'llvm' or link['library'] != pub.LIB or
            link['target_triple'] != inputs['target']['target_triple'] or
            link['function_count'] != row['modules'] or link['object_count'] != row['modules'] or
            link['library_size_bytes'] != library.stat().st_size or
            link['library_sha256'] != pub.digest(directory, pub.LIB) or
            link['toolchain_identity'] != inputs['link']['toolchain'] or
            pub.digest(directory, 'ee_functions.json') != row['metadata_sha256']):
        raise ValueError(f'{arm} runtime pair link receipt mismatch')


def link_identity_matches(recorded, current, *, runtime=False):
    if recorded == current:
        return True
    if not runtime:
        return False
    # This exact predecessor differs only in the way link inputs are
    # located. Runtime does not relink historical, hash-verified libraries.
    if ("module_store" not in recorded and "module_store" in current and
            recorded.get("linker") in {
                "2c8f00776e80ac72e2179acf83358eba737165496c12861e07d38930994cf430",
                "db84dc188e645ec89df318fe132f6f7626782ca06f5ddd2eacb2ede3823070d8"} and
            recorded.get("publisher") in {
                "994488e8b36bebf79bda967e1469041a9438c5aeeec8bab59f5195d5bad6edd8",
                "33b0e423f0663bda371ed43ec23b5327f7fd1f62cbd845c638aa213b425d0768"}):
        recorded = dict(recorded, linker=current["linker"], publisher=current["publisher"],
                        module_store=current["module_store"])
    # Runtime admission does not rebuild either library. Keep every
    # source, script, compiler and linker path/hash, option and target
    # comparison. Only the already-recorded build environment strings
    # may differ. Never execute a compiler selected by a receipt.
    if recorded.keys() != current.keys() or 'toolchain' not in recorded:
        return False
    if any(recorded[key] != current[key] for key in recorded if key != 'toolchain'):
        return False
    old, new = recorded['toolchain'], current['toolchain']
    if old.keys() != new.keys() or old.get('schema') != 'ee-link-toolchain-v1':
        return False
    if any(old[key] != new[key] for key in old if key != 'environment'):
        return False
    before, after = old.get('environment'), new.get('environment')
    return (isinstance(before, dict) and isinstance(after, dict) and
            before.keys() == after.keys() and
            all(isinstance(value, str) for env in (before, after) for value in env.values()))


def validate_pair(pair, elf, patches, *, runtime=False):
    pub.digest(pair, 'runtime-pair.json')
    record = ir.read_json(pair / 'runtime-pair.json')
    inputs = record['inputs']
    game, projection = pub.authenticate_projection(elf, patches, pair)
    # Exact prior preparer bytes (LF and CRLF) are compatible with the
    # unchanged plan/publication format. This is not a wildcard.
    preparers = {ir.digest(Path(__file__)),
                 '2af8309bd64e25ad5268eec9268065e4b3a5699f42cc976e61a2dbfe64f7980f',
                 '4494834a5f2a5a4dd150e576492863138e3c5506d78e1f4c4a7bab30d26c92c9',
                 '0a373b5251092f61eeae75cc832c3d1d48134c5d730bd4c34530d4b517507ca8',
                 '1539d36582e68a3367dcb8596fd9506d108bcfbfa6dcd8f7fbcdc8839ae55a1c'}
    if projection.get('schema') == 'ps2-static-patch-projection-v1':
        preparers.add('102bc027d1066e57cc4f0bc6fb2903c66465483aa18d42a3cd18118e9fdef1a2')
    if (record['schema'] != SCHEMA or record['complete'] is not True or
            record['runtime_launch_allowed'] is not False or record['key'] != digest_json(inputs) or
            pair.name != 'runtime-pair-' + record['key'][:24] or inputs['game'] != game or
            inputs['projection'] != projection or inputs['target'] != pub.native_identity(inputs['opt']) or
            not link_identity_matches(inputs['link'], pub.link_identity(), runtime=runtime) or
            inputs['preparer'] not in preparers or
            record['files'] != {name: pub.digest(pair, name) for name in FILES} or
            record['files']['original.elf'] != projection['original_elf']['sha256'] or
            record['files']['patched.elf'] != projection['projected_elf']['sha256'] or
            (pair / PLAN).read_bytes() != plan_bytes(projection)):
        raise ValueError('runtime pair identity or file integrity mismatch')
    for arm in ('original', 'projected'):
        validate_link(pair / arm, inputs, arm)
    return record


def prepare(elf, patches, bundle, generation, recomp, coverage, receipt):
    args = (elf, patches, bundle, generation, recomp, coverage, receipt)
    game, projection, report = pub.validate_generation(*args)
    static = pub.validate_bundle(bundle, elf, patches)
    prior = static['inputs']
    if (prior['generation'] != report['key'] or prior['comparison_sha256'] != pub.digest(generation, 'matched-comparison.json') or
            prior['projection'] != projection or prior['target'] != report['native']['target'] or
            prior['metadata_sha256'] != report['arms']['projected']['metadata_sha256']):
        raise ValueError('static publication does not belong to matched generation')
    plan = plan_bytes(projection)
    inputs = {'game': game, 'projection': projection, 'generation': report['key'],
              'comparison_sha256': prior['comparison_sha256'], 'publication': static['key'],
              'publication_sha256': pub.digest(bundle, 'publication.json'), 'target': prior['target'],
              'opt': prior['opt'], 'link': prior['link'], 'preparer': ir.digest(Path(__file__)),
              'arms': {arm: {key: report['arms'][arm][key] for key in ('modules', 'metadata_sha256')}
                       for arm in ('original', 'projected')}}
    key = digest_json(inputs)
    root = GENERATED_DIR / 'patches' / game
    root.mkdir(parents=True, exist_ok=True)
    if root.resolve() != root.absolute():
        raise ValueError('redirected runtime pair root')
    destination = root / ('runtime-pair-' + key[:24])
    if not destination.exists() and not destination.is_symlink():
        with tempfile.TemporaryDirectory(prefix='.pair-', dir=root) as temp:
            stage = Path(temp) / destination.name
            stage.mkdir()
            for arm in ('original', 'projected'):
                (stage / arm).mkdir()
            shutil.copyfile(elf, stage / 'original.elf')
            for name in ('patched.elf', 'projection.json'):
                shutil.copyfile(bundle / name, stage / name)
            (stage / PLAN).write_bytes(plan)
            for name in ('ee_functions.json', pub.LIB, pub.LIB + '.link.json'):
                shutil.copyfile(bundle / name, stage / 'projected' / name)
            for name in pub.FILES:
                copied = name if name in ('patched.elf', 'projection.json') else 'projected/' + name
                if pub.digest(stage, copied) != static['files'][name]:
                    raise ValueError('copied static publication differs from receipt')
            source = generation / 'original' / 'ir' / 'ee_functions.json'
            shutil.copyfile(source, stage / 'original' / source.name)
            subprocess.run([sys.executable, str(Path(pub.linker.__file__)), str(source),
                            str(generation / 'original' / 'objects'), str(stage / 'original' / pub.LIB),
                            '--data-dispatch', '--record-link-identity'], check=True)
            if (pub.validate_generation(*args) != (game, projection, report) or
                    pub.validate_bundle(bundle, elf, patches) != static or
                    pub.digest(generation, 'matched-comparison.json') != inputs['comparison_sha256'] or
                    pub.digest(bundle, 'publication.json') != inputs['publication_sha256']):
                raise ValueError('runtime pair inputs changed during preparation')
            record = {'schema': SCHEMA, 'complete': True, 'key': key, 'inputs': inputs,
                      'runtime_launch_allowed': False,
                      'files': {name: pub.digest(stage, name) for name in FILES}}
            ir.write_json(stage / 'runtime-pair.json', record)
            validate_pair(stage, elf, patches)
            try:
                stage.rename(destination)
            except OSError:
                if not destination.is_dir():
                    raise
    if validate_pair(destination, elf, patches)['key'] != key:
        raise ValueError('runtime pair key collision')
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    parser.add_argument('--patch-dir', type=Path, default=RUNTIME_DIR / 'patches')
    parser.add_argument('--select', type=Path)
    for name in ('publication', 'generation', 'ee-recomp', 'coverage-metadata', 'coverage-receipt'):
        parser.add_argument('--' + name, type=Path)
    args = parser.parse_args()
    try:
        elf, patches = (p.resolve(strict=True) for p in (args.elf, args.patch_dir))
        values = (args.publication, args.generation, args.ee_recomp, args.coverage_metadata, args.coverage_receipt)
        if args.select is not None:
            if any(values):
                raise ValueError('--select cannot be combined with preparation inputs')
            pair = args.select.resolve(strict=True)
        else:
            if not all(values):
                raise ValueError('preparation requires publication, generation, recompiler and coverage inputs')
            pair = prepare(elf, patches, *(p.resolve(strict=True) for p in values))
        record = validate_pair(pair, elf, patches)
        print(json.dumps({'pair': str(pair), 'key': record['key'], 'plan': str(pair / PLAN),
                          'original_library': str(pair / 'original' / pub.LIB),
                          'projected_library': str(pair / 'projected' / pub.LIB),
                          'runtime_launch_allowed': False}, indent=2))
        return 0
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f'Runtime pair refused: {error}\n')


if __name__ == '__main__':
    raise SystemExit(main())
