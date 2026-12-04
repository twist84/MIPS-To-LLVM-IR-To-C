#!/usr/bin/env python3
"""Conservative, recoverable cleanup for MIPS-To-LLVM-IR-To-C (Python 3.10+).

Preview by default. Stop the launcher, builds and replays first. No git clean.
Original ZIPs and required live inputs are never deleted. Archive-and-prune
preserves all files, except explicitly opted-in experimental host-build trees.
Patch compaction uses the linker's verified shared module store, never hardlinks.
Stop all generation, linking and replay processes before applying.
Use --patch-only for any game, or the default retail experiment cleanup preset.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import subprocess
import sys
import uuid
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools_r5900'))
import patch_cache_store as module_store

GAME = 'SLUS_214.42_DE2DF62D'
EXP = Path('runtime') / GAME / 'experiments'
PATCH = Path('generated/patches') / GAME
ACTIVE = 'matched-541f3d5cd26e1b124a509473'
PAIR = 'runtime-pair-d243df7150ab38e7a440f82c'
OLD = ('matched-90da2be278e4bde75931d061',
       'matched-2bea99c152d22e5bc9673e8d',
       'matched-2221bcf2319599b53f31dc3e',
       'matched-fe1762f52464739a02cdf7b7')
PROTECTED = {'patch-guest-pgo-p6e4g', 'patch-native-vu1-p6e4f',
             'patch-pipeline-p6e4h', 'patch-host-pgo-p6e4e',
             'ee-fmac-inline-p5e-comparison'}
REQUIRED = [EXP / (name + '.zip') for name in (
    'relaxed-runtime-p20-final-retail', 'relaxed-runtime-p21-ee-feedback',
    'relaxed-runtime-p22-ee-isolated', 'relaxed-runtime-p23-ee-offline',
    'relaxed-runtime-p24-ee-independent', 'relaxed-runtime-p25-ee-entry-timing',
    'relaxed-runtime-p26-ee-retail', 'patch-pipeline-p6e4h', 'patch-native-vu1-p6e4f')]
REQUIRED += [EXP / 'ee-fmac-inline-p5e-comparison/baseline/stderr.log',
             EXP / 'patch-native-vu1-p6e4f/native-vu1-inventory/vu1-static-receipt.json',
             Path('PS2_GAME/SLUS_214.42'), Path('runtime/memcards/slot1.ps2'),
             Path('build/CMakeCache.txt'), PATCH / ACTIVE / 'matched-comparison.json',
             PATCH / PAIR / 'runtime-pair.json']
for arm in ('original', 'projected'):
    REQUIRED += [EXP / f'patch-guest-pgo-p6e4g/guest-pgo-{arm}/use/game-translated.dll',
                 PATCH / ACTIVE / arm / 'ir/ee_functions.json',
                 PATCH / ACTIVE / arm / 'objects/objects.json',
                 PATCH / PAIR / arm / 'game-translated.dll']
BLOCK = 1024 * 1024
EXPERIMENT_RE = re.compile(r'(?:relaxed-runtime|gameplay-throughput)-p\d+[a-z0-9-]*\Z')


def gib(n):
    return f'{n / 2**30:,.3f} GiB'


def ordinary(path):
    s = path.lstat()
    if (stat.S_ISLNK(s.st_mode) or getattr(s, 'st_file_attributes', 0) & 0x400 or
            not (stat.S_ISREG(s.st_mode) or stat.S_ISDIR(s.st_mode))):
        raise ValueError(f'link, reparse point or special file: {path}')
    return s


def safe(root, path):
    # Check ancestors, not merely the final file. Never follow junctions.
    for i in range(1, len(path.relative_to(root).parts) + 1):
        ordinary(root.joinpath(*path.relative_to(root).parts[:i]))
    return path


def stamp(path):
    s = ordinary(path)
    if not stat.S_ISREG(s.st_mode):
        raise ValueError(f'not a file: {path}')
    return (s.st_size, s.st_mtime_ns, s.st_dev, s.st_ino)


def walk(folder):
    ordinary(folder)
    result = {}
    def onerror(error):
        raise error
    for current, dirs, files in os.walk(folder, followlinks=False, onerror=onerror):
        for name in dirs:
            ordinary(Path(current) / name)
        for name in files:
            path = Path(current) / name
            result[path.relative_to(folder).as_posix()] = stamp(path)
    return result


def sha(stream):
    h = hashlib.sha256()
    for chunk in iter(lambda: stream.read(BLOCK), b''):
        h.update(chunk)
    return h.hexdigest()


def digest(path):
    before = stamp(path)
    with path.open('rb') as f:
        value = sha(f)
    if stamp(path) != before:
        raise ValueError(f'file changed while hashing: {path}')
    return value


def zip_members(z):
    result = {}
    folded = set()
    for info in z.infolist():
        name = info.filename.replace('\\', '/').rstrip('/')
        p = PurePosixPath(name)
        if not name or p.is_absolute() or ':' in name or '..' in p.parts or name.casefold() in folded:
            raise ValueError(f'unsafe or duplicate ZIP member: {name}')
        if stat.S_ISLNK(info.external_attr >> 16):
            raise ValueError(f'ZIP symlink: {name}')
        folded.add(name.casefold())
        if not info.is_dir():
            result[name] = info
    if not result or z.testzip() is not None:
        raise ValueError('empty or corrupt ZIP')
    return result


def assert_untracked(root, path):
    if subprocess.check_output(['git', '-C', str(root), 'ls-files', '-z', '--',
                                path.relative_to(root).as_posix()]):
        raise ValueError(f'Git-tracked files present: {path}')


def archive_and_prune(root, folder, dest, apply=False, original=None, discard_build=False):
    """Keep original archive unchanged. Supplement missing or modified bytes."""
    safe(root, folder)
    assert_untracked(root, folder)
    initial = walk(folder)
    if not initial:
        print(f'SKIP empty folder: {folder.relative_to(root)}')
        return 0, 0
    total = sum(v[0] for v in initial.values())
    keep, duplicate, discarded = {}, {}, set()
    original_sha = None
    if original is not None:
        safe(root, original)
        original_sha = digest(original)
        with zipfile.ZipFile(original) as z:
            members = zip_members(z)
            for name, meta in initial.items():
                info = members.get(name)
                if info is not None and info.file_size == meta[0]:
                    value = digest(folder / name)
                    with z.open(info) as f:
                        equal = sha(f) == value
                    if equal:
                        duplicate[name] = value
                        continue
                    keep[name] = value
                elif discard_build and name.startswith('host-build/'):
                    discarded.add(name)
                else:
                    keep[name] = digest(folder / name)
        if not duplicate:
            raise ValueError('no byte-identical overlap with original ZIP')
    else:
        # Full standalone archive: no implicit discards.
        keep = {name: digest(folder / name) for name in initial}
    extra = sum(initial[n][0] for n in keep)
    dropped = sum(initial[n][0] for n in discarded)
    print(f'{folder.relative_to(root)}: {gib(total)} | archive {gib(extra)} | discard build {gib(dropped)}', flush=True)
    if not apply:
        return total, 0
    if keep:
        dest.parent.mkdir(parents=True, exist_ok=True)
        safe(root, dest.parent)
        if dest.exists() or dest.is_symlink():
            # Resume safely after a previous interrupted cleanup, only if all
            # expected bytes already exist in the supplemental archive.
            safe(root, dest)
            with zipfile.ZipFile(dest) as z:
                entries = zip_members(z)
                if set(entries) != set(keep):
                    raise ValueError(f'existing archive differs: {dest}')
                for name, expected in keep.items():
                    with z.open(entries[name]) as f:
                        if sha(f) != expected:
                            raise ValueError(f'existing archive content differs: {name}')
        else:
            tmp = dest.with_name(dest.name + '.' + uuid.uuid4().hex + '.partial')
            try:
                with zipfile.ZipFile(tmp, 'x', zipfile.ZIP_DEFLATED, compresslevel=3, allowZip64=True) as z:
                    for name in sorted(keep):
                        z.write(folder / name, name)
                with zipfile.ZipFile(tmp) as z:
                    entries = zip_members(z)
                    if set(entries) != set(keep):
                        raise ValueError('archive member inventory differs')
                    for name, expected in keep.items():
                        with z.open(entries[name]) as f:
                            if sha(f) != expected:
                                raise ValueError(f'archive verification failed: {name}')
                # Exclusive publication, no overwrite of a pre-existing ZIP.
                if dest.exists():
                    raise ValueError(f'archive destination appeared: {dest}')
                tmp.rename(dest)
            finally:
                if tmp.exists():
                    tmp.unlink()
        archive_sha = digest(dest)
    else:
        archive_sha = None
    if walk(folder) != initial or (original is not None and digest(original) != original_sha):
        raise ValueError('source tree or original ZIP changed; not removing')
    for name, expected in (keep | duplicate).items():
        if digest(folder / name) != expected:
            raise ValueError(f'source changed: {name}')
    if archive_sha is not None and digest(dest) != archive_sha:
        raise ValueError('new archive changed before deletion')
    # Rename first, so any partial removal cannot be mistaken for a live cache.
    retired = folder.with_name(folder.name + '.cleanup-' + uuid.uuid4().hex)
    folder.rename(retired)
    try:
        shutil.rmtree(retired)
    except OSError:
        print(f'Partial removal: {retired}; verified archives remain intact', file=sys.stderr)
        raise
    saved = dest.stat().st_size if keep else 0
    print(f'  Removed working tree. Supplement/full archive: {gib(saved)}', flush=True)
    return total, saved


def completed_generation(root, folder):
    safe(root, folder)
    assert_untracked(root, folder)
    path = safe(root, folder / 'matched-comparison.json')
    data = json.loads(path.read_text(encoding='utf-8'))
    if (data.get('schema') != 'ps2-matched-patch-ir-v1' or data.get('complete') is not True or
            data.get('native', {}).get('complete') is not True or
            data.get('native', {}).get('sample_unchanged') is not None or
            folder.name != 'matched-' + str(data.get('key', ''))[:24]):
        raise ValueError(f'not a completed matched generation: {folder}')
    return data


def compact_patches(root, patch, apply, materialize=False):
    safe(root, patch)
    assert_untracked(root, patch)
    generations = sorted(folder for folder in patch.glob("matched-*")
                         if re.fullmatch(r"matched-[0-9a-f]{24}", folder.name))
    if not generations:
        print("No matched patch generations.")
        return
    local = stored = 0
    planned = set()
    for folder in generations:
        safe(root, folder)
        assert_untracked(root, folder)
        marker = folder / "matched-comparison.json"
        if not marker.is_file():
            print(f"SKIP {folder.name}: missing receipt")
            continue
        receipt = json.loads(safe(root, marker).read_text(encoding="utf-8"))
        if receipt.get("complete") is not True:
            print(f"SKIP {folder.name}: incomplete generation")
            continue
        if materialize:
            size = module_store.materialize_generation(folder, apply=apply)
            print(f"{folder.name}: materialize {gib(size)}")
            stored += size
        else:
            result = module_store.compact_generation(folder, apply=apply, planned=planned)
            local += result["local_bytes"]
            stored += result["new_blob_bytes"]
            print(f"{folder.name}: local {gib(result['local_bytes'])}; "
                  f"new unique blobs {gib(result['new_blob_bytes'])}")
    if materialize:
        print(f"Local module bytes restored/planned: {gib(stored)}")
    else:
        print(f"Logical duplicate storage reduction: {gib(local - stored)} "
              "(excludes indexes; actual space depends on pre-existing hardlinks).")


def archive_log(root, path, apply):
    safe(root, path)
    assert_untracked(root, path)
    before = stamp(path)
    dest = path.with_name(path.name + '.cleanup.zip')
    value = digest(path)
    print(f'{path.relative_to(root)}: {gib(before[0])} | archive log')
    if not apply:
        return 0, 0
    if dest.exists():
        raise ValueError(f'log archive already exists: {dest}')
    tmp = dest.with_name(dest.name + '.' + uuid.uuid4().hex + '.partial')
    try:
        with zipfile.ZipFile(tmp, 'x', zipfile.ZIP_DEFLATED, compresslevel=3) as z:
            z.write(path, path.name)
        with zipfile.ZipFile(tmp) as z:
            entries = zip_members(z)
            if set(entries) != {path.name}:
                raise ValueError('log archive inventory differs')
            with z.open(entries[path.name]) as f:
                if sha(f) != value:
                    raise ValueError('log archive hash differs')
        if stamp(path) != before or digest(path) != value or dest.exists():
            raise ValueError('log or destination changed')
        tmp.rename(dest)
        path.unlink()
        return before[0], dest.stat().st_size
    finally:
        if tmp.exists():
            tmp.unlink()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[1])
    p.add_argument('--game', default=GAME, help='game cache directory for --patch-only')
    p.add_argument('--patch-only', action='store_true', help='only compact or materialize matched patch caches')
    p.add_argument('--apply', action='store_true', help='make changes; otherwise preview')
    p.add_argument('--discard-host-builds', action='store_true', help='omit rebuildable host-build trees in archived experiments')
    p.add_argument('--archive-pgo-work', action='store_true', help='archive PGO ir/control/generate staging; preserve use/ and profiles')
    group = p.add_mutually_exclusive_group()
    group.add_argument('--retire-generated', action='store_true', help='archive four named old matched generations and remove their live directories; restore before using old configurations')
    group.add_argument('--compact-patches', '--dedupe-generated', dest='compact_patches', action='store_true', help='store unique verified IR/objects once; preserve all generation receipts')
    group.add_argument('--materialize-patches', action='store_true', help='restore ordinary per-generation files for older tools; do not delete shared blobs')
    p.add_argument('--archive-legacy-generation', action='store_true', help='archive old 9c42b3c... generation; restore before using it')
    p.add_argument('--archive-logs', action='store_true', help='archive the three regional boot.log files (not controller recording)')
    args = p.parse_args()
    root = args.root.resolve(strict=True)
    git_root = Path(subprocess.check_output(['git', '-C', str(root), 'rev-parse', '--show-toplevel'], text=True).strip()).resolve()
    if git_root != root:
        p.error('--root must identify the repository root')
    if args.patch_only:
        if not (args.compact_patches or args.materialize_patches) or not re.fullmatch(r'[A-Za-z0-9_.-]+', args.game) or args.game in ('.', '..'):
            p.error('--patch-only requires --compact-patches or --materialize-patches and a safe --game')
        try:
            patch = root / 'generated' / 'patches' / args.game
            before = shutil.disk_usage(root).free
            print('APPLY' if args.apply else 'PREVIEW (no filesystem changes)')
            compact_patches(root, patch, args.apply, args.materialize_patches)
            if args.apply:
                print(f'Filesystem free-space change: {gib(shutil.disk_usage(root).free - before)}')
            return 0
        except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as exc:
            print(f'Patch cleanup stopped: {exc}', file=sys.stderr)
            return 1
    if args.game != GAME:
        p.error('other games require --patch-only')
    ex, patch = root / EXP, root / PATCH
    missing = []
    for rel in REQUIRED:
        try:
            safe(root, root / rel)
            if not (root / rel).is_file():
                missing.append(str(rel))
        except (OSError, ValueError):
            missing.append(str(rel))
    if missing:
        p.error('protected input missing or unsafe; no changes made:\n' + '\n'.join(missing))
    archive_root = root / 'runtime' / GAME / 'cleanup-archives'
    if archive_root.exists() or archive_root.is_symlink():
        safe(root, archive_root)
    print('APPLY' if args.apply else 'PREVIEW (no filesystem changes)', flush=True)
    print('Protected P27 and retail inputs verified present. Stop all builds and replays before applying.')
    before_free = shutil.disk_usage(root).free
    total = retained = errors = 0
    def run(action, *values, **kw):
        nonlocal total, retained, errors
        try:
            size, archive_size = action(*values, **kw)
            total += size
            retained += archive_size
        except (OSError, ValueError, KeyError, RuntimeError, zipfile.BadZipFile, subprocess.SubprocessError) as exc:
            print(f'SKIP: {exc}', file=sys.stderr, flush=True)
            errors += 1
    for folder in sorted(ex.iterdir()):
        if folder.name in PROTECTED or not EXPERIMENT_RE.fullmatch(folder.name):
            continue
        if not folder.is_dir():
            continue
        original = ex / (folder.name + '.zip')
        if not original.is_file():
            print(f'SKIP {folder.name}: no original ZIP')
            continue
        run(archive_and_prune, root, folder, ex / (folder.name + '.supplemental.zip'),
            args.apply, original, args.discard_host_builds)
    if args.archive_pgo_work:
        pgo = ex / 'patch-guest-pgo-p6e4g'
        for arm in ('original', 'projected'):
            for name in ('ir', 'control', 'generate'):
                folder = pgo / ('guest-pgo-' + arm) / name
                if folder.is_dir():
                    run(archive_and_prune, root, folder, archive_root / 'pgo' / f'{arm}-{name}.zip', args.apply)
    if args.retire_generated:
        for name in OLD:
            folder = patch / name
            if folder.is_dir():
                try:
                    completed_generation(root, folder)
                    if any((folder / arm / kind / module_store.INDEX).exists()
                           for arm in ('original', 'projected') for kind in ('ir', 'objects')):
                        raise ValueError('materialize shared generation before standalone archival')
                except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
                    print(f'SKIP {name}: {exc}', file=sys.stderr)
                    errors += 1
                    continue
                run(archive_and_prune, root, folder, archive_root / 'generated' / (name + '.zip'), args.apply)
    if args.archive_legacy_generation:
        folder = patch / '9c42b3c0008145a009bd36d4'
        if folder.is_dir():
            run(archive_and_prune, root, folder, archive_root / 'generated' / (folder.name + '.zip'), args.apply)
    if args.archive_logs:
        for game in (GAME, 'SLES_541.61_5333BEB3', 'SLPS_256.42_197E9907'):
            path = root / 'runtime' / game / 'boot.log'
            if path.is_file():
                run(archive_log, root, path, args.apply)
    if args.compact_patches or args.materialize_patches:
        try:
            compact_patches(root, patch, args.apply, args.materialize_patches)
        except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as exc:
            print(f'Patch compaction stopped: {exc}', file=sys.stderr)
            errors += 1
    print(f'\nLogical size of reviewed archive/prune candidates: {gib(total)}')
    if args.apply:
        print(f'Archive/prune logical reduction: {gib(total - retained)}')
        print(f'Filesystem free-space change: {gib(shutil.disk_usage(root).free - before_free)} (includes unrelated activity)')
    else:
        print('Preview only. Actual archive sizes and physical savings are not yet known.')
    print(f'Errors: {errors}; original archives, active runtime pair, retail PGO use libraries, native VU1, recording, game files, memory cards and main build retained.')
    return int(errors != 0)


if __name__ == '__main__':
    raise SystemExit(main())
