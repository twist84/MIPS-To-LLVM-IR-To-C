"""Canonical runtime PPM receipts and report consistency against Python."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
sys.path.insert(0, str(ROOT / "tests_r5900" / "tools"))
from audit_runtime_baseline import inspect_archive
from test_runtime_baseline import BaselineTest


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="runtime-capture-") as temp:
        root = Path(temp).resolve()
        archive = BaselineTest().fixture(root)
        with zipfile.ZipFile(archive, "a") as z:
            z.writestr("gs-webgpu-display.ppm", b"P6\n2 1\n255\n\n\r\x00\xff\x20\x09")
        names = ("first-boot.json", "replay-provenance.json", "boot.log",
                 "gs-webgpu.ppm", "gs-webgpu-display.ppm")
        report, provenance, log, raw, display = [root / name for name in names]
        with zipfile.ZipFile(archive) as z:
            for name in names:
                (root / name).write_bytes(z.read(name))
        cmd = [str(cli), "runtime-capture", str(report), str(provenance), str(log)]
        full = [*cmd, str(raw), str(display), "200", "300"]
        before = {p: p.read_bytes() for p in root.iterdir()}
        result = json.loads(subprocess.run(full, capture_output=True, check=True).stdout)
        oracle = inspect_archive(archive, 200, 300)
        assert result["schema"] == "ps2-runtime-capture-observation-v1"
        assert not result["runtime_launch_allowed"]
        for key in ("whole_run", "late_window", "presentation", "raw_ppm", "display_ppm",
                    "aspect_transitions"):
            assert result[key] == oracle[key], key
        for path, key in ((report, "report_sha256"), (provenance, "provenance_sha256"),
                          (log, "log_sha256")):
            assert result[key] == hashlib.sha256(before[path]).hexdigest()
        for raw_arg, display_arg in ((str(raw), "-"), ("-", str(display)), ("-", "-")):
            result = json.loads(subprocess.run([*cmd, raw_arg, display_arg],
                                               capture_output=True, check=True).stdout)
            assert result["raw_ppm"] == (oracle["raw_ppm"] if raw_arg != "-" else None)
            assert result["display_ppm"] == (oracle["display_ppm"] if display_arg != "-" else None)
        assert {p: p.read_bytes() for p in root.iterdir()} == before

        def refuse(path, data):
            path.write_bytes(data)
            result = subprocess.run(full, capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            path.write_bytes(before[path])

        for malformed in (b"", b"P3\n1 1\n255\nabc", b"P6\n0 1\n255\n",
                          b"P6\n1 1\n256\nabc", b"P6\n1 1\n255\nab",
                          b"P6\n1 1\n255\nabcd", b"P6\n1 1 1\n255\nabc",
                          b"P6\n18446744073709551615 18446744073709551615\n255\nabc",
                          b"P6\n18446744073709551616 1\n255\nabc"):
            refuse(raw, malformed)
            refuse(display, malformed)
        refuse(raw, b"P6\n2 1\n255\nabcdef")
        for field, value in (("file_written", False), ("width", 2), ("height", 2)):
            data = json.loads(before[report])
            data["m2_gs_presentation"]["captures"]["gpu_display"][field] = value
            refuse(report, json.dumps(data).encode())
        log.write_bytes(before[log] + b"[gpu] display aspect=21:9\r\n"
                        b"[gpu] display aspect=32:9\n[gpu] display aspect=unknown\n")
        result = json.loads(subprocess.run(full, capture_output=True, check=True).stdout)
        assert result["aspect_transitions"] == ["16:9", "21:9", "32:9"]
        log.write_bytes(before[log])
        assert subprocess.run([*cmd, str(root / "missing.ppm"), "-"],
                              capture_output=True).returncode != 0
        alias = root / "alias.ppm"
        try:
            alias.symlink_to(raw)
        except OSError:
            pass
        else:
            assert subprocess.run([*cmd, str(alias), "-"], capture_output=True).returncode != 0
    print("Runtime capture differential passed")


if __name__ == "__main__":
    main()
