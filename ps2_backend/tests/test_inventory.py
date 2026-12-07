"""Native read-only shared module verification and adversarial manifest fixtures."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
import patch_cache_store as reference
from audit_c23_inventory import discover


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0

    def invoke(folder, expected, ok=True):
        nonlocal count
        run = subprocess.run([str(cli), "verify-inventory", str(folder), str(expected)],
                             capture_output=True, encoding="utf-8", errors="replace")
        assert run.returncode == (0 if ok else 1), run
        if ok:
            assert json.loads(run.stdout) == json.loads(expected.read_text(encoding="utf-8"))
        else:
            assert not run.stdout, run
        count += 1

    with tempfile.TemporaryDirectory(prefix="native-inventory-") as temp:
        root = Path(temp).resolve()
        artifacts = root / "artifacts"
        artifacts.mkdir()
        (artifacts / "nested").mkdir()
        (artifacts / "nested" / "module.ll").write_bytes(b"fixture")
        (artifacts / "a.bc").write_bytes(b"bitcode")
        (artifacts / "metadata.json").write_bytes(b"{}")
        (artifacts / "empty").touch()
        before = {p.relative_to(artifacts).as_posix(): p.read_bytes()
                  for p in artifacts.rglob("*") if p.is_file()}

        def artifact_inventory(mode, folder=artifacts, ok=True):
            run = subprocess.run([str(cli), "artifact-inventory", str(folder), mode],
                                 capture_output=True, encoding="utf-8", errors="replace")
            assert run.returncode == (0 if ok else 1), run
            if not ok:
                assert not run.stdout, run
                return None
            result = json.loads(run.stdout)
            assert result["schema"] == "ps2-artifact-inventory-v1"
            assert result["mode"] == mode and not result["runtime_launch_allowed"]
            assert result["file_count"] == len(result["files"])
            assert result["total_bytes"] == sum(row["size_bytes"] for row in result["files"].values())
            return result["files"]

        expected_all = {name: {"sha256": hashlib.sha256(data).hexdigest(),
                               "size_bytes": len(data)} for name, data in before.items()}
        assert artifact_inventory("all") == expected_all
        # Compare recursive IR discovery with the independent Python audit.
        expected_ir = {relative: {"sha256": sha, "size_bytes": size}
                       for (_, relative), (_, sha, size) in discover({"fixture": artifacts}).items()}
        assert artifact_inventory("ir") == expected_ir
        # Verify a prior inventory with an independently supplied receipt hash.
        receipt_path = root / "artifact-receipt.json"

        def verify_artifacts(receipt, expected_hash=None, ok=True):
            if expected_hash is None:
                expected_hash = hashlib.sha256(receipt.read_bytes()).hexdigest()
            run = subprocess.run([str(cli), "verify-artifact-inventory", str(artifacts),
                                  str(receipt), expected_hash], capture_output=True,
                                 encoding="utf-8", errors="replace")
            assert run.returncode == (0 if ok else 1), run
            if ok:
                assert json.loads(run.stdout) == json.loads(receipt.read_bytes())
            else:
                assert not run.stdout, run

        for mode in ("all", "ir"):
            original_receipt = subprocess.check_output(
                [str(cli), "artifact-inventory", str(artifacts), mode])
            receipt_path.write_bytes(original_receipt)
            verify_artifacts(receipt_path)
            verify_artifacts(receipt_path, "0" * 64, ok=False)
            module = artifacts / "a.bc"
            original_module = module.read_bytes()
            module.write_bytes(b"changed")
            verify_artifacts(receipt_path, ok=False)
            module.write_bytes(original_module)
            extra = artifacts / "extra.ll"
            extra.touch()
            verify_artifacts(receipt_path, ok=False)
            extra.unlink()
            wrong = json.loads(original_receipt)
            wrong["file_count"] = True
            receipt_path.write_text(json.dumps(wrong), encoding="utf-8")
            verify_artifacts(receipt_path, ok=False)
            receipt_path.write_bytes(b'{"schema":"ps2-artifact-inventory-v1","mode":"all","mode":"ir"}')
            verify_artifacts(receipt_path, ok=False)
            inside = artifacts / "receipt.json"
            inside.write_bytes(original_receipt)
            verify_artifacts(inside, ok=False)
            inside.unlink()
            receipt_path.write_bytes(original_receipt)
            verify_artifacts(receipt_path)
        artifact_inventory("invalid", ok=False)
        empty = root / "empty-artifacts"
        empty.mkdir()
        artifact_inventory("all", empty, ok=False)
        artifact_inventory("ir", empty, ok=False)
        artifact_inventory("all", artifacts / "a.bc", ok=False)
        link = artifacts / "ignored-link"
        try:
            link.symlink_to(artifacts / "a.bc")
        except OSError:
            pass
        else:
            artifact_inventory("all", ok=False)
            artifact_inventory("ir", ok=False)
            link.unlink()
        assert {p.relative_to(artifacts).as_posix(): p.read_bytes()
                for p in artifacts.rglob("*") if p.is_file()} == before
        game = root / "generated" / "patches" / "TEST"
        expected = root / "expected.json"
        for kind, suffix, manifest in (("ir", ".ll", "ee_functions.json"),
                                       ("objects", ".o", "objects.json")):
            folder = game / ("matched-" + "1" * 24) / "original" / kind
            folder.mkdir(parents=True)
            marker = folder / manifest
            marker.write_text("{}", encoding="utf-8")
            local = folder / ("a" + suffix)
            local.write_bytes(b"fixture")
            hashes = {local.name: hashlib.sha256(b"fixture").hexdigest()}
            expected.write_text(json.dumps(hashes), encoding="utf-8")
            invoke(folder, expected)
            local.write_bytes(b"corrupt")
            invoke(folder, expected, False)
            local.write_bytes(bytes(range(256)) * 513)
            expected.write_text(json.dumps({local.name: hashlib.sha256(local.read_bytes()).hexdigest()}),
                                encoding="utf-8")
            invoke(folder, expected)
            local.write_bytes(b"")
            expected.write_text(json.dumps({local.name: hashlib.sha256(b"").hexdigest()}), encoding="utf-8")
            invoke(folder, expected)
            local.write_bytes(b"fixture")
            expected.write_text(json.dumps(hashes), encoding="utf-8")
            extra = folder / ("extra" + suffix)
            extra.touch()
            invoke(folder, expected, False)
            extra.unlink()
            reference.compact(folder, hashes, apply=True)
            index = folder / reference.INDEX
            original_index = index.read_bytes()
            blob = reference.View(folder).resolve(local.name, hashes[local.name])
            assert not local.exists()
            invoke(folder, expected)
            local.write_bytes(b"fixture")
            invoke(folder, expected)
            local.write_bytes(b"corrupt")
            invoke(folder, expected, False)
            local.unlink()
            blob.write_bytes(b"corrupt")
            invoke(folder, expected, False)
            blob.write_bytes(b"fixture")
            marker.write_text("[]", encoding="utf-8")
            invoke(folder, expected, False)
            marker.write_text("{}", encoding="utf-8")
            for bad in [b"{}", b'{"schema":null}', b'{"schema":1,"schema":2}',
                        b'{"schema":"\xff"}', b'{"schema":"\\ud800"}',
                        b'{"schema":01}', b'{"schema":NaN}', b'{} trailing', b'{}\0trailing', b'\xef\xbb\xbf{}']:
                index.write_bytes(bad)
                invoke(folder, expected, False)
            index.write_bytes(original_index)
            for bad in [b"{}", b"[]", b'{"a":"bad"}', b'{"../a.ll":"' + b"0"*64 + b'"}',
                        b'{"x":"\\uZZZZ"}', b"["*130 + b"0" + b"]"*130,
                        b'{"a":0,"\\u0061":1}']:
                expected.write_bytes(bad)
                invoke(folder, expected, False)
            expected.write_text(json.dumps(hashes), encoding="utf-8")
            invoke(folder, expected)
            assert index.read_bytes() == original_index and blob.read_bytes() == b"fixture"
            try:
                local.symlink_to(blob)
            except (OSError, NotImplementedError):
                pass
            else:
                invoke(folder, expected, False)
                local.unlink()
    print(f"native cache inventory: {count} cases passed")


if __name__ == "__main__":
    main()
