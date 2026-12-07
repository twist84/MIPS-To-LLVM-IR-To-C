"""Shared stopped-report projection and historical runtime counter parity."""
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
    with tempfile.TemporaryDirectory(prefix="runtime-report-") as temp:
        root = Path(temp).resolve()
        archive = BaselineTest().fixture(root)
        oracle = inspect_archive(archive, 200, 300)
        report, provenance = root / "first-boot.json", root / "replay-provenance.json"
        with zipfile.ZipFile(archive) as z:
            for path in (report, provenance):
                path.write_bytes(z.read(path.name))
        cmd = [str(cli), "runtime-observation", str(report), str(provenance)]
        before = {p: p.read_bytes() for p in root.iterdir()}
        actual = json.loads(subprocess.run(cmd, capture_output=True, check=True).stdout)
        assert actual["schema"] == "ps2-runtime-report-observation-v1"
        assert not actual["runtime_launch_allowed"]
        assert actual["report_sha256"] == hashlib.sha256(before[report]).hexdigest()
        assert actual["provenance_sha256"] == hashlib.sha256(before[provenance]).hexdigest()
        for key in ("source_revision", "tracked_tree_dirty", "pad_replay_configured",
                    "environment", "guest_instruction_attempts", "vu1_worker", "runtime_profile"):
            assert actual[key] == oracle[key], key
        assert actual["dispatches"] == oracle["whole_run"]["last_dispatch"]
        assert actual["guest_fields_started"] == oracle["whole_run"]["last_field"]
        assert actual["presentation"] == {k: oracle["presentation"][k]
                                          for k in actual["presentation"]}
        assert {p: p.read_bytes() for p in root.iterdir()} == before

        def refuse(path, value, command=cmd):
            old = path.read_bytes()
            path.write_bytes(value)
            result = subprocess.run(command, capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            path.write_bytes(old)

        def changed(path, field, value, command=cmd):
            data = json.loads(path.read_bytes())
            data[field] = value
            refuse(path, json.dumps(data).encode(), command)

        changed(report, "schema", "unknown")
        changed(report, "snapshot_kind", "periodic")
        changed(report, "dispatches", -1)
        changed(report, "dispatches", True)
        changed(report, "gs_fields_started", 61)
        changed(provenance, "schema", "unknown")
        changed(provenance, "tracked_tree_dirty", 0)
        refuse(report, b'{"schema":"x","schema":"ee-game-run-report-v1"}')
        data = json.loads(before[report])
        for field, value in (("window_present_succeeded", 59),
                             ("valid_scanout_attempts", 61),
                             ("window_present_attempts", -1)):
            presentation = dict(data["m2_gs_presentation"])
            presentation[field] = value
            changed(report, "m2_gs_presentation", presentation)

        stopped_cmd = [str(cli), "stopped-report", str(report), "400"]
        # Historical observation does not require the finalizer's register
        # and exit fields; the stopped-report projection does.
        assert subprocess.run(stopped_cmd, capture_output=True).returncode != 0
        data.update(gpr_lo=[0] * 32, entry_pc="0x1000", final_pc="0x1004",
                    exit_reason="fixture", dispatch_status=0)
        report.write_text(json.dumps(data), encoding="utf-8")
        stopped = json.loads(subprocess.run(stopped_cmd, capture_output=True, check=True).stdout)
        assert stopped == {"sha256": hashlib.sha256(report.read_bytes()).hexdigest(),
                           **{key: data[key] for key in ("entry_pc", "final_pc", "dispatches",
                              "exit_reason", "dispatch_status", "guest_instruction_attempts")}}
        changed(report, "snapshot_kind", "periodic", stopped_cmd)
        changed(report, "gpr_lo", [0] * 31, stopped_cmd)
        changed(report, "dispatches", 401, stopped_cmd)
        for limit in ("399", "-1", "1x", "18446744073709551616"):
            result = subprocess.run([*stopped_cmd[:-1], limit], capture_output=True)
            assert result.returncode != 0 and not result.stdout
        redirected = root / "redirect.json"
        try:
            redirected.symlink_to(report)
        except OSError:
            pass
        else:
            assert subprocess.run([*stopped_cmd[:2], str(redirected), "400"],
                                  capture_output=True).returncode != 0
    print("Runtime report differential passed")


if __name__ == "__main__":
    main()
