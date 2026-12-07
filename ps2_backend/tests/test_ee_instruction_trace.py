"""Cycle-neutral native EE trace validator against the independent Python oracle."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
ORACLE = ROOT / "tools_r5900" / "compare_ee_instruction_traces.py"


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="ee-instruction-trace-") as temp:
        root = Path(temp).resolve()
        native, report, reference = [root / name for name in ("native.csv", "report.json", "ref.csv")]
        trace = ("attempt,pc,opcode_word\n"
                 "101,0x00100000,0x24020000\n"
                 "108,0x00100008,0x8c620000\n"
                 "109,0x0010000c,0x1040fffe\n"
                 "110,0x00100010,0x00000000\n"
                 "111,0x00100008,0x8c620000\n"
                 "112,0x0010000c,0x1040fffe\n"
                 "113,0x00100010,0x00000000\n"
                 "# truncated=true range=0x00100000:0x00100010\n")
        external = ("cycle,pc,opcode_word\n"
                    "10,0x00100000,0x24020000\n"
                    "11,0x00100008,0x8c620000\n"
                    "11,0x0010000c,0x1040fffe\n"
                    "14,0x00100010,0x00000000\n"
                    "15,0x00100008,0x8c620000\n"
                    "15,0x0010000c,0x1040fffe\n"
                    "18,0x00100010,0x00000000\n"
                    "19,0x00100008,0x8c620000\n")
        native.write_bytes(b"\xef\xbb\xbf" + trace.replace("\n", "\r\n").encode())
        reference.write_bytes(external.encode())
        data = {"guest_instruction_attempts": 200, "snapshot_kind": "stopped",
                "exit_name": "LOOP_BUDGET", "dispatches": 12, "final_pc": 0x00100008}
        report.write_text(json.dumps(data), encoding="utf-8")
        pattern = "0x00100008,0x0010000c,0x00100010"
        cmd = [str(cli), "ee-instruction-trace", str(native)]
        oracle = [sys.executable, str(ORACLE), str(native)]
        full = [*cmd, str(report), pattern, str(reference), "test-fixture-not-hardware"]
        oracle_full = [*oracle, "--report", str(report), "--loop-pcs", pattern,
                       "--reference", str(reference), "--reference-provenance", "test-fixture-not-hardware"]

        def compare(args, expected_args):
            before = {p: p.read_bytes() for p in root.iterdir()}
            actual = json.loads(subprocess.run(args, capture_output=True, check=True).stdout)
            expected = json.loads(subprocess.run(expected_args, capture_output=True, check=True).stdout)
            for key, value in expected.items():
                assert actual[key] == value, key
            assert not actual["runtime_launch_allowed"]
            for path, key in ((native, "native_sha256"), (report, "report_sha256"),
                              (reference, "reference_sha256")):
                if key in actual:
                    assert actual[key] == hashlib.sha256(before[path]).hexdigest()
            assert {p: p.read_bytes() for p in root.iterdir()} == before
            return actual

        compare(full, oracle_full)
        plain = compare(cmd, oracle)
        assert "reference" not in plain and "terminal" not in plain and "ee_cycles" not in plain
        compare([*cmd, str(report), pattern], [*oracle, "--report", str(report), "--loop-pcs", pattern])

        def refuse(path, payload, args=full):
            old = path.read_bytes()
            path.write_bytes(payload)
            result = subprocess.run(args, capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            path.write_bytes(old)

        refuse(native, trace.replace("# truncated=true range=0x00100000:0x00100010\n", "").encode())
        refuse(native, trace.replace("0x00100008", "0x00100009", 1).encode())
        refuse(native, trace.replace("112,0x0010000c", "119,0x0010000c").encode())
        refuse(native, trace.replace("truncated=true", "truncated=false").encode())
        refuse(native, trace.replace("0x00100000:0x00100010", "0x00100008:0x00100010").encode())
        refuse(native, (trace + "114,0x00100008,0x8c620000\n").encode())
        refuse(native, trace.replace("101,", "18446744073709551616,", 1).encode())
        refuse(reference, external.replace("0x1040fffe", "0x10400004", 1).encode())
        refuse(reference, external.replace("14,0x00100010", "9,0x00100010").encode())
        refuse(reference, external.split("18,")[0].encode())
        refuse(reference, (external + "# footer\n").encode())
        refuse(report, json.dumps({**data, "guest_instruction_attempts": 112}).encode())
        refuse(report, json.dumps({**data, "snapshot_kind": "in_progress"}).encode())
        for args in ([*cmd, str(report), pattern, str(reference)],
                     [*cmd, str(report), pattern, str(reference), ""],
                     [*cmd, "-", "0x100001"]):
            result = subprocess.run(args, capture_output=True)
            assert result.returncode != 0 and not result.stdout
        native.write_text(trace.replace("truncated=true", "truncated=false"), encoding="utf-8")
        reference.write_text(external.rsplit("19,", 1)[0], encoding="utf-8")
        compare(full, oracle_full)
    print("EE instruction trace differential passed")


if __name__ == "__main__":
    main()
