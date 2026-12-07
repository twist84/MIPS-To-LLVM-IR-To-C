"""Native recovery archive staging; Python and 7-Zip are test oracles only."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile

CLI = Path(sys.argv[1]).resolve()


def main():
    with tempfile.TemporaryDirectory(prefix="native-archive-") as temp:
        root = Path(temp).resolve()
        data = {"ir/00001000.ll": b"fixture IR", "O2/objects/objects.json": b"{}"}
        inventory = {"schema": "ee-recovery-ir-backup-v1",
                     "files": {name: {"size": len(value), "sha256": hashlib.sha256(value).hexdigest()}
                               for name, value in data.items()}}
        receipt = json.dumps(inventory).encode("utf-8")
        files = {**data, "backup-inventory.json": receipt}

        def invoke(path, destination, ok=True, sha=None):
            digest = sha or hashlib.sha256(path.read_bytes()).hexdigest()
            result = subprocess.run([str(CLI), "stage-ir-archive", str(path), digest, str(destination)],
                                    capture_output=True, encoding="utf-8", timeout=120)
            assert (result.returncode == 0) == ok, result
            if ok:
                assert json.loads(result.stdout) == inventory
                actual = {p.relative_to(destination).as_posix(): p.read_bytes()
                          for p in destination.rglob("*") if p.is_file()}
                assert actual == files
            else:
                assert not result.stdout, result

        def make_zip(path, payload):
            with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
                for name, value in payload.items():
                    archive.writestr(name, value)

        good = root / "good.zip"
        make_zip(good, files)
        out = root / "zip-out"
        invoke(good, out)
        invoke(good, out, False)
        refused = root / "refused"
        invoke(good, refused, False, sha="0" * 64)
        assert not refused.exists()
        bad = root / "bad.zip"
        for payload in (
            {**files, "../escaped.ll": b"bad"},
            {**files, "/absolute.ll": b"bad"},
            {**files, "ir/../escape.ll": b"bad"},
            {**files, "ir/CON.ll": b"bad"},
            {**files, "ir/00001000.LL": b"bad"},
            {**files, "IR/other.ll": b"bad"},
            {**files, "ir/00001000.ll/child.ll": b"bad"},
            {**files, "native.dll": b"bad"},
            {**files, "ir/00001000.ll": b"corruption"},
            data,
        ):
            make_zip(bad, payload)
            invoke(bad, refused, False)
            assert not refused.exists()
        with zipfile.ZipFile(bad, "w") as archive:
            for name, value in files.items():
                archive.writestr(name, value)
            link = zipfile.ZipInfo("ir/link.ll")
            link.create_system = 3
            link.external_attr = (stat.S_IFLNK | 0o777) << 16
            archive.writestr(link, "../escape.ll")
        invoke(bad, refused, False)
        assert not refused.exists()
        assert not (root / "escaped.ll").exists()

        # Create archives from an unpacked verified tree. Independent readers
        # check native writer output, not just our own staging implementation.
        source = root / "input"
        source.mkdir()
        for name, value in files.items():
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(value)

        def create(fmt, level, dest, ok=True):
            result = subprocess.run([str(CLI), "create-ir-archive", str(source),
                                     fmt, str(level), str(dest)],
                                    capture_output=True, encoding="utf-8", timeout=120)
            assert (result.returncode == 0) == ok, result
            if not ok:
                assert not result.stdout, result
                return None
            report = json.loads(result.stdout)
            archive = dest / ("backup." + fmt)
            assert report["schema"] == "ps2-ir-archive-v1"
            assert report["round_trip_verified"] is True
            assert report["archive"] == archive.name
            assert report["format"] == fmt and report["compression_level"] == level
            assert report["sha256"] == hashlib.sha256(archive.read_bytes()).hexdigest()
            assert report["size"] == archive.stat().st_size
            assert report["inventory_sha256"] == hashlib.sha256(receipt).hexdigest()
            assert report["files"] == len(files)
            assert report["expanded_bytes"] == sum(map(len, files.values()))
            assert list(dest.iterdir()) == [archive]
            assert {p.relative_to(source).as_posix(): p.read_bytes()
                    for p in source.rglob("*") if p.is_file()} == files
            invoke(archive, root / ("native-" + fmt + "-out"), sha=report["sha256"])
            return archive

        native_zip = create("zip", 3, root / "native-zip")
        with zipfile.ZipFile(native_zip) as archive:
            assert archive.testzip() is None
            assert set(archive.namelist()) == set(files)
            assert {name: archive.read(name) for name in files} == files
        native_7z = create("7z", 1, root / "native-7z")
        create("zip", 3, root / "native-zip", False)
        create("zip", 3, source / "nested", False)
        assert not (source / "nested").exists()
        create("zip", 0, refused, False)
        create("zip", 10, refused, False)
        create("tar", 3, refused, False)
        (source / "ir/00001000.ll").write_bytes(b"corrupt")
        create("7z", 1, refused, False)
        (source / "ir/00001000.ll").write_bytes(data["ir/00001000.ll"])
        assert not refused.exists()

        # An independent solid LZMA2 archive is required in CI.
        seven_zip = next((shutil.which(name) for name in ("7z", "7zz", "7za")
                          if shutil.which(name)), None)
        if not seven_zip and os.name == "nt":
            candidate = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "7-Zip/7z.exe"
            if candidate.is_file():
                seven_zip = str(candidate)
        if seven_zip:
            subprocess.run([seven_zip, "t", str(native_7z)], check=True,
                           capture_output=True, timeout=120)
            external = root / "external-7z"
            external.mkdir()
            subprocess.run([seven_zip, "x", "-y", "-o" + str(external), str(native_7z)],
                           check=True, capture_output=True, timeout=120)
            assert {p.relative_to(external).as_posix(): p.read_bytes()
                    for p in external.rglob("*") if p.is_file()} == files
            archive = root / "legacy.7z"
            subprocess.run([seven_zip, "a", "-t7z", "-m0=LZMA2", "-ms=on", "-y",
                            str(archive), "*"], cwd=source, check=True, capture_output=True, timeout=120)
            invoke(archive, root / "7z-out")
        else:
            assert os.environ.get("PS2_REQUIRE_7ZIP_FIXTURE") != "1", "7-Zip fixture producer missing"
            print("7-Zip fixture skipped; ZIP fixtures passed")
        print("Native archive creation and staging fixtures passed")


if __name__ == "__main__":
    main()
