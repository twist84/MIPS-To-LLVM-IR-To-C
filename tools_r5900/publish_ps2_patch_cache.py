#!/usr/bin/env python3
"""Atomically publish a verified static PNACH library without launching it."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from build_ps2_patch_objects import select_reusable
from compare_ps2_patch_ir import authenticate_projection
from refresh_ps2_patch_ir import digest_json, native_identity, tooling_identity, check_delta, storage_tooling
from audit_ps2_patch_gameplay import coverage_delta
from refresh_ps2_patch_ir import coverage_reference
from r5900_layout import GENERATED_DIR, RUNTIME_DIR
import link_native_objects as linker
import run_game
import shared_ee_ir as ir
import patch_cache_store as module_store

LIB = 'game-translated.dll' if sys.platform == 'win32' else 'game-translated.so'
FILES = ('patched.elf', 'projection.json', 'ee_functions.json', LIB, LIB + '.link.json')
SCHEMA = 'ps2-static-native-publication-v1'


def digest(root, name):
    path = root / name
    if path.resolve(strict=True) != path or not path.is_file():
        raise ValueError(f'redirected or missing file: {path}')
    return ir.digest(path)


def validate_generation(elf, patches, projection, generation, recomp, coverage, receipt):
    game, patch = authenticate_projection(elf, patches, projection)
    report = ir.read_json(generation / 'matched-comparison.json')
    inputs, native = report['inputs'], report['native']
    if (report['schema'] != 'ps2-matched-patch-ir-v1' or report['complete'] is not True or
            report['runtime_executed'] is not False or report['key'] != digest_json(inputs) or
            inputs['projection'] != patch or inputs['native'] is not True or inputs['sample'] is not None or
            native['complete'] is not True or native['sample_unchanged'] is not None or
            inputs['recompiler'] != ir.digest(recomp) or
            storage_tooling(inputs['tooling'], tooling_identity(True)) != tooling_identity(True) or
            inputs['sources'] != run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp) or
            inputs['coverage_metadata'] != ir.digest(coverage) or inputs['coverage_receipt'] != ir.digest(receipt) or
            inputs['native_target'] != native_identity(inputs['opt']) or native['target'] != inputs['native_target'] or
            native['emitter_sha256'] != inputs['tooling']['verify_ir.py']):
        raise ValueError('incompatible or incomplete matched generation')
    production = coverage_reference(coverage, receipt, patch['original_elf'])
    metas, hashes = {}, {}
    for arm in ('original', 'projected'):
        directory, objects = generation / arm / 'ir', generation / arm / 'objects'
        metas[arm] = ir.read_json(directory / 'ee_functions.json')
        hashes[arm] = run_game.hash_ir_modules(directory, metas[arm]['functions'], require_owned_directory=True)
        row = report['arms'][arm]
        covered = coverage_delta(production, metas[arm])
        if (digest(directory, 'ee_functions.json') != row['metadata_sha256'] or hashes[arm] != row['ir_sha256'] or
                len(hashes[arm]) != row['modules'] or covered != row['coverage'] or covered['missing_dispatch_entries'] or
                covered['missing_production_block_pcs'] or digest(objects, 'objects.json') != native['manifest_sha256'][arm]):
            raise ValueError('matched inventory or coverage changed')
        _, misses = select_reusable(ir.read_json(objects / 'objects.json'), hashes[arm], hashes[arm], objects, native['target'])
        if misses:
            raise ValueError('native object integrity failure')
    delta = check_delta(metas['original'], metas['projected'], hashes['original'], hashes['projected'], patch['writes'])
    if delta != report['seeded'] or any(delta[k] for k in ('uncovered', 'unchanged_affected', 'unattributed_changes', 'lost_blocks')):
        raise ValueError('matched patch delta failed')
    return game, patch, report


def link_identity():
    root = run_game.SOURCE_DIR
    files = sorted(p for directory in ('src/runtime', 'src/ee', 'include') for p in (root / directory).rglob('*')
                   if p.is_file() and p.suffix in ('.h', '.hpp', '.inl', '.cpp'))
    return {'toolchain': linker.link_toolchain_identity(data_dispatch=True), 'linker': ir.digest(Path(linker.__file__)),
            'publisher': ir.digest(Path(__file__)), 'module_store': ir.digest(Path(module_store.__file__)), 'sources': {p.relative_to(root).as_posix(): ir.digest(p) for p in files}}


def validate_bundle(bundle, elf, patches):
    record = ir.read_json(bundle / 'publication.json')
    inputs = record['inputs']
    game, projection = authenticate_projection(elf, patches, bundle)
    if (record['schema'] != SCHEMA or record['complete'] is not True or record['runtime_timing_implemented'] is not False or
            record['key'] != digest_json(inputs) or bundle.name != 'published-' + record['key'][:24] or
            inputs['game'] != game or inputs['projection'] != projection or inputs['target'] != native_identity(inputs['opt']) or
            inputs['link'] != link_identity() or record['files'] != {name: digest(bundle, name) for name in FILES}):
        raise ValueError('publication identity or file integrity mismatch')
    link = ir.read_json(bundle / (LIB + '.link.json'))
    if (record['files']['ee_functions.json'] != inputs['metadata_sha256'] or link['complete'] is not True or
            link['backend'] != 'llvm' or link['library'] != LIB or link['target_triple'] != inputs['target']['target_triple'] or
            link['function_count'] != inputs['modules'] or link['object_count'] != inputs['modules'] or
            link['library_sha256'] != record['files'][LIB] or link['library_size_bytes'] != (bundle / LIB).stat().st_size or
            link['toolchain_identity'] != inputs['link']['toolchain']):
        raise ValueError('linked library receipt mismatch')
    return record


def publish(elf, patches, projection, generation, recomp, coverage, receipt):
    args = (elf, patches, projection, generation, recomp, coverage, receipt)
    game, patch, report = validate_generation(*args)
    inputs = {'game': game, 'projection': patch, 'generation': report['key'],
              'comparison_sha256': digest(generation, 'matched-comparison.json'),
              'metadata_sha256': report['arms']['projected']['metadata_sha256'], 'target': report['native']['target'],
              'opt': report['inputs']['opt'], 'modules': report['arms']['projected']['modules'], 'link': link_identity()}
    key = digest_json(inputs)
    root = GENERATED_DIR / 'patches' / game
    root.mkdir(parents=True, exist_ok=True)
    if root.resolve() != root.absolute():
        raise ValueError('redirected publication root')
    destination = root / ('published-' + key[:24])
    if not destination.exists() and not destination.is_symlink():
        with tempfile.TemporaryDirectory(prefix='.publish-', dir=root) as temp:
            stage = Path(temp) / destination.name
            stage.mkdir()
            for name in ('patched.elf', 'projection.json'):
                shutil.copyfile(projection / name, stage / name)
            source = generation / 'projected' / 'ir' / 'ee_functions.json'
            shutil.copyfile(source, stage / 'ee_functions.json')
            subprocess.run([sys.executable, str(Path(linker.__file__)), str(source), str(generation / 'projected' / 'objects'),
                            str(stage / LIB), '--data-dispatch', '--record-link-identity'], check=True)
            record = {'schema': SCHEMA, 'complete': True, 'key': key, 'inputs': inputs,
                      'runtime_timing_implemented': False, 'files': {name: digest(stage, name) for name in FILES}}
            if validate_generation(*args) != (game, patch, report) or digest(generation, 'matched-comparison.json') != inputs['comparison_sha256']:
                raise ValueError('generation changed during publication')
            ir.write_json(stage / 'publication.json', record)
            validate_bundle(stage, elf, patches)
            try:
                stage.rename(destination)
            except OSError:
                if not destination.is_dir():
                    raise
    if validate_bundle(destination, elf, patches)['key'] != key:
        raise ValueError('publication key collision')
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    parser.add_argument('--patch-dir', type=Path, default=RUNTIME_DIR / 'patches')
    parser.add_argument('--select', type=Path, help='Authenticate an existing publication, not execute it')
    for name in ('projection', 'generation', 'ee-recomp', 'coverage-metadata', 'coverage-receipt'):
        parser.add_argument('--' + name, type=Path)
    args = parser.parse_args()
    try:
        elf, patches = (p.resolve(strict=True) for p in (args.elf, args.patch_dir))
        values = (args.projection, args.generation, args.ee_recomp, args.coverage_metadata, args.coverage_receipt)
        if args.select is not None:
            if any(values):
                raise ValueError('--select cannot be combined with publication inputs')
            bundle = args.select.resolve(strict=True)
        else:
            if not all(values):
                raise ValueError('publication requires projection, generation, recompiler and coverage inputs')
            bundle = publish(elf, patches, *(p.resolve(strict=True) for p in values))
        record = validate_bundle(bundle, elf, patches)
        print(json.dumps({'publication': str(bundle), 'key': record['key'], 'elf': str(bundle / 'patched.elf'),
                          'library': str(bundle / LIB), 'runtime_launch_allowed': False,
                          'reason': 'continuous PNACH timing not implemented'}, indent=2))
        return 0
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f'Patch publication refused: {error}\n')


if __name__ == '__main__':
    raise SystemExit(main())
