"""M2 native dispatch observations against the historical Python analyser."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from analyze_m2_dispatch_trace import analyze


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="m2-dispatch-") as temp:
        root = Path(temp).resolve()
        log, report, catalog = [root / name for name in ("boot.log", "report.json", "catalog.json")]
        data = {"schema": "ee-game-run-report-v1", "snapshot_kind": "stopped",
                "dispatches": 14000, "ee_cycle_source": "reference_compatibility",
                "gs_fields_started": 5, "scheduler_yields": 1}
        trace = (
            "HLE DMAC IRQ: channel=1\r\n"
            "+ ee_game_runner --gs-webgpu-snapshot=old.ppm\n"
            "  + C:/ps2/ee_game_runner.exe --ee-clock=reference-compat --gs-snapshot=out.ppm\n"
            "dispatch=1 pc=0x00001000 -> 0x00001004 reason=RETURN(0) status=1\n"
            "dispatch=2 pc=0x00001004 -> 0x00001004 reason=HOST_YIELD(6) status=0\n"
            "dispatch=2 pc=0x00001004 -> 0x80000180 reason=EXCEPTION(1) status=0\n"
            "HLE INTC IRQ: cause=2 pending=0x4 epc=0x00001004 cause=3\n"
            "dispatch=6000 pc=0x1000 -> 0x1004 reason=RETURN(0) status=1 trailing\n"
            "dispatch=6001 pc=0x1000 -> 0x1004 reason=RETURN(0) status=1\n"
            "dispatch=12500 pc=0x2000 -> 0x2004 reason=RETURN(0) status=1\n"
            "dispatch=12501 pc=0x2000 -> 0x2004 reason=RETURN(0) status=1\n"
            "dispatch=14000 pc=0x2004 -> 0x2000 reason=RETURN(0) status=1\n"
            "dispatch=14001 pc=0x2004 -> 0x2000 reason=RETURN(0) status=1\n"
            "IOP HLE RPC committed: seq=13 server=0x80000006 method=0x0 "
            "path=cdrom0:/SIO2MAN.IRX;1 load_status=0 started=1\n"
            "dispatch=1 pc=0x1004 -> 0x1000 reason=RETURN(0) status=1\n"
            "dispatch=unrelated\n"
            "HLE DMAC IRQ: channel=3\n")
        log.write_bytes(trace.encode("ascii"))
        report.write_text(json.dumps(data), encoding="utf-8")
        catalog.write_text(json.dumps({"schema": "iop-disc-catalog-v1",
                                      "elf_sha256": "fixture", "runtime_rpc_commit_count": 1}),
                           encoding="utf-8")
        cmd = [str(cli), "m2-dispatch-trace", str(log), str(report)]

        def compare(top=12, maximum=200000, args=None):
            before = {p: p.read_bytes() for p in root.iterdir()}
            result = json.loads(subprocess.run(args or [*cmd, str(top), str(maximum)],
                                               capture_output=True, check=True).stdout)
            oracle = analyze(log, json.loads(report.read_bytes()), top, maximum)
            for key, value in oracle.items():
                assert result[key] == value, key
            assert not result["runtime_launch_allowed"]
            assert result["inputs"]["boot_log_sha256"] == hashlib.sha256(before[log]).hexdigest()
            assert result["inputs"]["report_sha256"] == hashlib.sha256(before[report]).hexdigest()
            assert {p: p.read_bytes() for p in root.iterdir()} == before
            return result

        compare(args=cmd)
        for limit in (1, 2, 3, 200000):
            compare(1, limit)
        result = compare(3, 200000, [*cmd, "3", "200000", str(catalog), "fixture-revision"])
        assert result["revision"] == "fixture-revision"
        assert result["catalog_evidence"] == {
            "elf_sha256": "fixture", "elf_sha256_provenance": "catalog_field_not_rehashed_elf",
            "rpc_commits_reported": 1, "rpc_commits_logged": 1, "rpc_count_agrees": True}
        assert result["inputs"]["catalog_sha256"] == hashlib.sha256(catalog.read_bytes()).hexdigest()
        catalog.write_text(json.dumps({"schema": "iop-disc-catalog-v1", "runtime_rpc_commit_count": 2}))
        assert not compare(3, 200000, [*cmd, "3", "200000", str(catalog)])["catalog_evidence"]["rpc_count_agrees"]

        def refuse(path, payload, args=None):
            old = path.read_bytes()
            path.write_bytes(payload)
            result = subprocess.run(args or cmd, capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            path.write_bytes(old)

        refuse(report, json.dumps({**data, "snapshot_kind": "in_progress"}).encode())
        refuse(report, json.dumps({**data, "dispatches": -1}).encode())
        refuse(log, b"dispatch=1 pc=0x100000000 -> 0x0 reason=RETURN(0) status=1\n")
        refuse(log, b"dispatch=18446744073709551616 pc=0x0 -> 0x0 reason=RETURN(0) status=1\n")
        refuse(catalog, b'{"schema":"wrong"}', [*cmd, "3", "200000", str(catalog)])
        for top, maximum in (("0", "1"), ("65", "1"), ("1", "0"), ("1", "1000001")):
            result = subprocess.run([*cmd, top, maximum], capture_output=True)
            assert result.returncode != 0 and not result.stdout
        log.write_bytes(b"HLE INTC IRQ: cause=1\n")
        report.write_text(json.dumps({"schema": "ee-game-run-report-v1", "dispatches": 0}))
        compare()
    print("M2 dispatch trace differential passed")


if __name__ == "__main__":
    main()
