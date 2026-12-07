"""Native timing samples compared with the independent archive observation."""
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
from test_runtime_baseline import BaselineTest, row


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="runtime-timing-") as temp:
        root = Path(temp).resolve()
        archive = BaselineTest().fixture(root)
        report, provenance, log = [root / name for name in
                                   ("first-boot.json", "replay-provenance.json", "boot.log")]
        with zipfile.ZipFile(archive) as z:
            for path in (report, provenance, log):
                path.write_bytes(z.read(path.name))
        cmd = [str(cli), "runtime-timing", str(report), str(provenance), str(log)]
        before = {p: p.read_bytes() for p in root.iterdir()}
        for first, last in ((0, 400), (200, 300), (101, 299), (201, 299),
                            (300, 401), (35000000, 39500000)):
            oracle = inspect_archive(archive, first, last)
            actual = json.loads(subprocess.run([*cmd, str(first), str(last)],
                                               capture_output=True, check=True).stdout)
            assert actual["schema"] == "ps2-runtime-timing-observation-v1"
            assert not actual["runtime_launch_allowed"]
            assert actual["log_sha256"] == hashlib.sha256(before[log]).hexdigest()
            assert actual["progress_samples"] == 3
            assert actual["requested_dispatch_window"] == [first, last]
            for key in ("whole_run", "late_window", "presentation"):
                assert actual[key] == oracle[key], (first, last, key)
        default = json.loads(subprocess.run(cmd, capture_output=True, check=True).stdout)
        assert default["late_window"] is None
        assert {p: p.read_bytes() for p in root.iterdir()} == before

        # CRLF and non-timing lines must not change the numeric results.
        log.write_bytes(b"unrelated\r\n" + before[log].replace(b"\n", b"\r\n"))
        actual = json.loads(subprocess.run(cmd, capture_output=True, check=True).stdout)
        assert actual["whole_run"] == default["whole_run"]

        def refuse(text):
            log.write_bytes(text)
            result = subprocess.run(cmd, capture_output=True)
            assert result.returncode != 0 and not result.stdout, result

        final = row("timing", 400, 1000, 60)
        refuse(b"no terminal record\n")
        refuse((final * 2).encode())
        refuse((final + row("progress", 100, 200, 10)).encode())
        refuse((row("progress", 200, 500, 30) + row("progress", 100, 200, 10) + final).encode())
        refuse((row("progress", 100, 200, 10) + row("progress", 200, 199, 20) + final).encode())
        refuse(row("timing", 401, 1000, 60).encode())
        refuse(row("timing", 400, 1000, 61).encode())
        refuse(row("timing", 400, 0, 60).encode())
        refuse(final.replace("native_ms=1.0", "native_ms=nan", 1).encode())
        refuse(final.replace("dispatched=400", "dispatched=18446744073709551616").encode())
        log.write_bytes(before[log])
        for first, last in (("100", "100"), ("100", "99"), ("-1", "100"), ("1x", "100")):
            invalid = subprocess.run([*cmd, first, last], capture_output=True)
            assert invalid.returncode != 0 and not invalid.stdout
    print("Runtime timing differential passed")


if __name__ == "__main__":
    main()
