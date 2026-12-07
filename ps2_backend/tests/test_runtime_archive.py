"""Historical runtime ZIP observations using the independent Python oracle."""
import hashlib
import json
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import warnings
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
sys.path.insert(0, str(ROOT / "tests_r5900" / "tools"))
from audit_runtime_baseline import inspect_archive
from test_runtime_baseline import BaselineTest


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="runtime-archive-") as temp:
        root = Path(temp).resolve()
        source = BaselineTest().fixture(root)
        with zipfile.ZipFile(source) as z:
            payload = {name: z.read(name) for name in z.namelist()}
        payload["gs-webgpu-display.ppm"] = b"P6\n2 1\n255\nabcdef"
        payload["logs/extra.txt"] = b"unrelated payload with CRC"
        good, bad, scratch = root / "good.zip", root / "bad.zip", root / "scratch"

        def create(path, files, compression=zipfile.ZIP_DEFLATED):
            with zipfile.ZipFile(path, "w", compression=compression) as z:
                for name, data in files.items():
                    z.writestr(name, data)

        def invoke(path, ok=True, expected=None, window=("200", "300")):
            before = path.read_bytes()
            digest = hashlib.sha256(before).hexdigest()
            result = subprocess.run([str(cli), "runtime-archive", str(path),
                                     expected if expected is not None else digest,
                                     str(scratch), *window], capture_output=True, timeout=120)
            assert (result.returncode == 0) == ok, result
            assert path.read_bytes() == before
            assert not scratch.exists()
            if not ok:
                assert not result.stdout, result
                return None
            actual = json.loads(result.stdout)
            assert actual["schema"] == "ps2-runtime-archive-observation-v1"
            assert not actual["runtime_launch_allowed"]
            assert actual["archive_sha256"] == digest
            assert actual["archive_size"] == len(before)
            oracle = inspect_archive(path, 200, 300)
            for key in ("source_revision", "tracked_tree_dirty", "pad_replay_configured",
                        "environment", "whole_run", "late_window", "guest_instruction_attempts",
                        "presentation", "raw_ppm", "display_ppm", "aspect_transitions",
                        "vu1_worker", "runtime_profile"):
                assert actual[key] == oracle[key], key
            with zipfile.ZipFile(path) as z:
                assert actual["archive_entries"] == len(z.namelist())
                assert actual["expanded_bytes"] == sum(i.file_size for i in z.infolist())
                assert actual["evidence_member_hashes"] == {
                    name: hashlib.sha256(z.read(name)).hexdigest() for name in z.namelist()
                    if name in {"first-boot.json", "replay-provenance.json", "boot.log",
                                "gs-webgpu.ppm", "gs-webgpu-display.ppm"}}
            return actual

        create(good, payload)
        invoke(good)
        invoke(good, False, expected="0" * 64)
        invoke(good, False, window=("300", "200"))
        for optional in ("gs-webgpu.ppm", "gs-webgpu-display.ppm"):
            create(bad, {k: v for k, v in payload.items() if k != optional})
            invoke(bad)
        for required in ("first-boot.json", "replay-provenance.json", "boot.log"):
            create(bad, {k: v for k, v in payload.items() if k != required})
            invoke(bad, False)
        for name in ("../escaped", "/absolute", "logs/../escape", "BOOT.LOG"):
            create(bad, {**payload, name: b"bad"})
            invoke(bad, False)
        assert not (root / "escaped").exists()
        create(bad, {**payload, "gs-webgpu.ppm": b"bad image"})
        invoke(bad, False)
        create(bad, payload)
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            with zipfile.ZipFile(bad, "a") as z:
                z.writestr("boot.log", payload["boot.log"])
        invoke(bad, False)
        create(bad, payload)
        with zipfile.ZipFile(bad, "a") as z:
            link = zipfile.ZipInfo("logs/link")
            link.create_system = 3
            link.external_attr = (stat.S_IFLNK | 0o777) << 16
            z.writestr(link, "../boot.log")
        invoke(bad, False)

        # Corrupt an unselected member while keeping archive identity
        # self-consistent. Reading only selected members would miss this.
        create(bad, payload, zipfile.ZIP_STORED)
        data = bytearray(bad.read_bytes())
        offset = data.index(payload["logs/extra.txt"])
        data[offset] ^= 1
        bad.write_bytes(data)
        invoke(bad, False)
        create(bad, payload)
        bad.write_bytes(bad.read_bytes()[:-22])
        invoke(bad, False)

        scratch.mkdir()
        sentinel = scratch / "keep"
        sentinel.write_bytes(b"untouched")
        result = subprocess.run([str(cli), "runtime-archive", str(good),
                                 hashlib.sha256(good.read_bytes()).hexdigest(),
                                 str(scratch)], capture_output=True)
        assert result.returncode != 0 and not result.stdout
        assert sentinel.read_bytes() == b"untouched"
    print("Runtime archive differential passed")


if __name__ == "__main__":
    main()
