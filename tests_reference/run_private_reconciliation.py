"""Build exact local revisions and run four-image reconciliation privately."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile

import private_archive

import reconcile_discovery as rd


def git(root, *args):
    result = subprocess.run(['git', '-C', str(root), *args], check=True,
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    return result.stdout.strip()


def revision(value):
    if not re.fullmatch(r'[0-9a-f]{40}', value):
        raise ValueError('Expected full Git revision')
    return value


def verify_checkout(root, expected):
    if Path(git(root, 'rev-parse', '--show-toplevel')).resolve() != root.resolve():
        raise ValueError('Expected an independent repository checkout')
    if git(root, 'rev-parse', 'HEAD') != revision(expected):
        raise ValueError('Checkout revision mismatch')
    if git(root, 'status', '--porcelain', '--untracked-files=no', '--ignore-submodules=all'):
        raise ValueError('Tracked checkout modifications detected')


def verify_sources(parent, reference, expected_parent):
    verify_checkout(parent, expected_parent)
    gitlink = git(parent, 'ls-tree', 'HEAD', '--', 'r5900')
    match = re.fullmatch(r'160000 commit ([0-9a-f]{40})\tr5900', gitlink)
    if not match:
        raise ValueError('Missing R5900 gitlink')
    verify_checkout(parent / 'r5900', match[1])
    expected_reference = rd.read_limited(parent / 'tests_reference/revision.txt', 128).decode('ascii').strip()
    verify_checkout(reference, expected_reference)


def private_rows(manifest, parent, reference, archive=None, directory=None):
    manifest = manifest.resolve()
    rows = rd.read_manifest(rd.read_limited(manifest, 64 * 1024), cold=True)
    rows = {key: {field: value if archive is not None and field == 'elf'
                  else (manifest.parent / value).resolve() for field, value in row.items()}
            for key, row in rows.items()}
    paths = [manifest, *(path for row in rows.values() for path in row.values()
                        if isinstance(path, Path))]
    if archive is not None:
        paths.append(archive.resolve())
    for path in paths:
        if any(path.is_relative_to(root.resolve()) for root in (parent, reference)):
            raise ValueError('Private inputs must be outside source checkouts')
    if archive is not None:
        return private_archive.stage(archive, rows, directory)
    rd.preflight(rows)
    return rows


def cmake(*args):
    # Configure/build output is local developer diagnostics, not report stdout.
    subprocess.run(['cmake', *map(str, args)], stdout=sys.stderr, check=True)


def build_tools(parent, reference, work, jobs):
    prefix = work / 'prefix'
    ref_build = work / 'reference'
    prod_build = work / 'production'
    consumer_build = work / 'consumer'
    cmake('-S', reference, '-B', ref_build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
          '-DEE_REFERENCE_BUILD_TESTS=OFF', '-DEE_REFERENCE_BUILD_TOOLS=OFF', '-DEE_REFERENCE_INSTALL=ON')
    cmake('--install', ref_build, '--prefix', prefix)
    cmake('-S', parent, '-B', prod_build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
          '-DBUILD_TESTING=OFF', '-DMIPS_BUILD_R5900=ON', '-DMIPS_BUILD_R3000A=OFF',
          '-DMIPS_BUILD_EE_REFERENCE_TESTS=OFF')
    cmake('--build', prod_build, '--parallel', jobs, '--target', 'ee_recomp', 'ee_discovery_audit')
    cmake('-S', parent, '-B', consumer_build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
          '-DMIPS_BUILD_R5900=OFF', '-DMIPS_BUILD_R3000A=OFF', '-DMIPS_BUILD_EE_REFERENCE_TESTS=ON',
          f'-DCMAKE_PREFIX_PATH={prefix}')
    cmake('--build', consumer_build, '--parallel', jobs, '--target', 'ee_reference_discovery_test')
    suffix = '.exe' if sys.platform == 'win32' else ''
    tools = (prod_build / 'r5900' / f'ee_recomp{suffix}',
             prod_build / 'r5900' / f'ee_discovery_audit{suffix}',
             consumer_build / 'tests_reference' / f'ee_reference_discovery_test{suffix}')
    if not all(tool.is_file() for tool in tools):
        raise ValueError('Expected native discovery tools were not built')
    return tuple([str(tool)] for tool in tools)


def run(parent, reference, expected_parent, manifest, jobs, archive=None):
    verify_sources(parent, reference, expected_parent)
    archive_hash = rd.digest(archive) if archive is not None else None
    with tempfile.TemporaryDirectory(prefix='ee-private-build-') as directory:
        rows = private_rows(manifest, parent, reference, archive, Path(directory) / 'inputs')
        before = rd.preflight(rows)
        recompiler, audit, consumer = build_tools(parent, reference, Path(directory), jobs)
        verify_sources(parent, reference, expected_parent)
        for key, row in rows.items():
            rd.require_unchanged(row, before[key])
        result = rd.reconcile_four(rows, audit, consumer, recompiler)
        verify_sources(parent, reference, expected_parent)
        for key, row in rows.items():
            rd.require_unchanged(row, before[key])
        if archive is not None and rd.digest(archive) != archive_hash:
            raise ValueError('Archive changed during reconciliation')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--parent', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--expected-parent', required=True)
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--archive', type=Path, help='Use exact ZIP member names as ELF values')
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    if not 1 <= args.jobs <= 32:
        parser.error('--jobs must be in 1..32')
    try:
        result = run(args.parent.resolve(), args.reference.resolve(), args.expected_parent,
                     args.manifest, args.jobs, args.archive)
    except (OSError, ValueError, RecursionError, subprocess.CalledProcessError, zipfile.BadZipFile, RuntimeError):
        print('Private build or reconciliation failed; inspect local build diagnostics', file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
