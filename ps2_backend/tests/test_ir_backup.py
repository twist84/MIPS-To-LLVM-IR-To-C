"""Read-only native recovery backup verification against the legacy oracle."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from cache_backup import verify_ir_backup

CLI = Path(sys.argv[1]).resolve()


def run(root, ok):
    result = subprocess.run([str(CLI), "verify-ir-backup", str(root)],
                            capture_output=True, encoding="utf-8", timeout=60)
    assert (result.returncode == 0) == ok, result
    if ok:
        assert json.loads(result.stdout) == verify_ir_backup(root)
    else:
        assert not result.stdout, result


def main():
    with tempfile.TemporaryDirectory(prefix="ir-backup-") as temp:
        # Windows hosted TEMP may contain an 8.3 alias. Supply the actual
        # canonical path as required by the native ordinary-directory guard.
        root = Path(temp).resolve() / "backup"
        root.mkdir()
        receipt = root / "backup-inventory.json"
        paths = ("ir/00000000.ll", "ir/ee_functions.json", "ir/.shared-ir-provenance.json",
                 "translation-cache.json", "O2/objects/objects.json",
                 "legacy-old/IR-O2/shared-ir.json", "ir/é.ll")
        files = {}
        for name in paths:
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            data = name.encode("utf-8")
            path.write_bytes(data)
            files[name] = {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
        inventory = {"schema": "ee-recovery-ir-backup-v1", "files": files}

        def publish():
            receipt.write_text(json.dumps(inventory), encoding="utf-8")

        def plan(ok):
            result = subprocess.run([str(CLI), "plan-ir-backup", str(root)],
                                    capture_output=True, encoding="utf-8", timeout=60)
            assert (result.returncode == 0) == ok, result
            if ok:
                assert json.loads(result.stdout) == inventory
            else:
                assert not result.stdout, result

        plan(True)
        assert not receipt.exists()
        unexpected = root / "native.dll"
        unexpected.write_bytes(b"not a recovery artifact")
        plan(False)
        unexpected.unlink()
        plan(True)
        publish()
        plan(False)
        run(root, True)
        target = root / paths[0]
        original = target.read_bytes()
        stamp = target.stat()
        target.write_bytes(bytes([original[0] ^ 1]) + original[1:])
        os.utime(target, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
        run(root, False)
        target.write_bytes(original)
        target.unlink()
        run(root, False)
        target.write_bytes(original)
        extra = root / "ir/extra.ll"
        extra.write_bytes(b"extra")
        run(root, False)
        extra.unlink()
        extra = root / "O2/objects/native.o"
        extra.write_bytes(b"object")
        files["O2/objects/native.o"] = {"size": 6, "sha256": hashlib.sha256(b"object").hexdigest()}
        publish()
        run(root, False)
        extra.unlink()
        del files["O2/objects/native.o"]
        files["../outside.ll"] = dict(files[paths[0]])
        publish()
        run(root, False)
        del files["../outside.ll"]
        files[paths[0]]["size"] = True
        publish()
        run(root, False)
        files[paths[0]]["size"] = len(original)
        publish()
        valid = receipt.read_bytes()
        receipt.write_text('{"schema":"ee-recovery-ir-backup-v1","files":{},"files":{}}', encoding="utf-8")
        run(root, False)
        receipt.write_bytes(valid)
        link = root / "redirected"
        try:
            link.symlink_to(root / "ir", target_is_directory=True)
        except OSError:
            pass  # Windows symlink creation may require developer mode.
        else:
            run(root, False)
            receipt.unlink()
            plan(False)
            link.unlink()
            receipt.write_bytes(valid)
        run(root, True)
        receipt.unlink()
        plan(True)
        receipt.write_bytes(valid)
        assert receipt.read_bytes() == valid
        assert target.read_bytes() == original

        def copy_backup(command, source, destination, ok=True):
            result = subprocess.run([str(CLI), command, str(source), str(destination)],
                                    capture_output=True, encoding="utf-8", timeout=60)
            assert (result.returncode == 0) == ok, result
            if ok:
                assert json.loads(result.stdout) == inventory == verify_ir_backup(destination)
                for name in files:
                    assert (source / name).read_bytes() == (destination / name).read_bytes()
            else:
                assert not result.stdout, result

        staged = root.parent / "staged"
        copy_backup("stage-ir-backup", root, staged)
        assert (staged / receipt.name).read_bytes() == valid
        copy_backup("stage-ir-backup", root, staged, False)
        copy_backup("stage-ir-backup", root, root / "nested", False)
        assert not (root / "nested").exists()
        assert receipt.read_bytes() == valid
        target.write_bytes(b"corrupt")
        refused = root.parent / "refused"
        copy_backup("stage-ir-backup", root, refused, False)
        assert not refused.exists()
        target.write_bytes(original)

        # Reproduce the useful IR partition from a displaced tree without
        # moving or deleting its native objects, reports or receipts.
        receipt.unlink()
        payload = root / "O2/objects/native.o"
        payload.write_bytes(b"keep native bytes")
        report = root / "diagnostics.log"
        report.write_bytes(b"keep diagnostics")
        created = root.parent / "created"
        copy_backup("create-ir-backup", root, created)
        assert payload.read_bytes() == b"keep native bytes"
        assert report.read_bytes() == b"keep diagnostics"
        assert not (created / "O2/objects/native.o").exists()
        assert not (created / report.name).exists()
        assert not receipt.exists()
        copy_backup("create-ir-backup", root, created, False)
        copy_backup("create-ir-backup", root, root / "nested", False)
        assert not (root / "nested").exists()
        empty = root.parent / "no-ir"
        empty.mkdir()
        (empty / "translation-cache.json").write_text("{}", encoding="utf-8")
        copy_backup("create-ir-backup", empty, refused, False)
        assert not refused.exists()
        try:
            (root / "redirected").symlink_to(root / "ir", target_is_directory=True)
        except OSError:
            pass
        else:
            copy_backup("create-ir-backup", root, refused, False)
            assert not refused.exists()
            (root / "redirected").unlink()
        assert target.read_bytes() == original
    print("Native IR backup inventory and staging differential passed")


if __name__ == "__main__":
    main()
