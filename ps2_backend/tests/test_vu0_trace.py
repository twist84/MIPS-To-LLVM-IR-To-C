"""Native VU0 trace comparison against the unchanged Python oracle."""
import copy
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
ORACLE = ROOT / "tools_r5900" / "compare_vu0_traces.py"
SPEC = importlib.util.spec_from_file_location(
    "vu0_fixture", ROOT / "tests_r5900" / "tools" / "test_compare_vu0_traces.py")
FIXTURE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(FIXTURE)


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="vu0-trace-") as temp:
        left, right = [Path(temp).resolve() / name for name in ("left.jsonl", "right.jsonl")]
        reference = FIXTURE.make_trace("pcsx2")
        candidate = FIXTURE.make_trace("candidate")

        def write(path, records):
            path.write_bytes(("\r\n" + "\r\n".join(json.dumps(x) for x in records)).encode())

        def run():
            before = [p.read_bytes() for p in (left, right)]
            actual = subprocess.run([str(cli), "vu0-trace-compare", str(left), str(right)],
                                    capture_output=True, text=True)
            expected = subprocess.run([sys.executable, str(ORACLE), str(left), str(right)],
                                      capture_output=True, text=True)
            assert [p.read_bytes() for p in (left, right)] == before
            return actual, expected

        def compare(a, b, code, message=""):
            write(left, a)
            write(right, b)
            actual, expected = run()
            assert actual.returncode == expected.returncode == code, (actual, expected)
            if code == 2:
                assert not actual.stdout and message in actual.stderr, actual
            else:
                assert actual.stdout == expected.stdout, (actual, expected)
                assert message in actual.stdout, actual

        compare(reference, candidate, 0, "match exactly")
        # Historical numeric flag and current boolean producer representations.
        numeric = copy.deepcopy(reference)
        boolean = copy.deepcopy(candidate)
        for value in (0, 1):
            numeric[0]["initial_state"]["m_bit"] = value
            numeric[1]["state"]["m_bit"] = value
            boolean[0]["initial_state"]["m_bit"] = bool(value)
            boolean[1]["state"]["m_bit"] = bool(value)
            compare(numeric, boolean, 0, "match exactly")
        changed = copy.deepcopy(candidate)
        changed[1].update(pc=8, lower=0, upper=1)
        state = changed[1]["state"]
        state.update(cycle=5, branch=1, branch_pc=16, delay_branch_pc=24,
                     take_delay_branch=True, vi_backup_cycles=3, vi_backup_register=7,
                     vi_backup_old_value=12, e_bit=1, m_bit=True, vpu_status=0,
                     running=False, micro_pc=16, tpc=2, data_sha256="b" * 64)
        state["vi"][7] = 0xffffffff
        state["vf"][7][2] = 0x12345678
        compare(reference, changed, 1, "VF7.z")
        changed[1]["state"]["vf"] = [[1, 2, 3, 4] for _ in range(32)]
        compare(reference, changed, 1, "additional difference(s)")
        longer = copy.deepcopy(changed)
        longer.append(dict(longer[-1], step=1))
        compare(reference, longer, 1, "step count differs")
        longer[-1]["step"] = 2
        compare(reference, longer, 2, "step ordinal")
        compare(reference[:1], candidate[:1], 0)
        for field, value in (("program_sha256", "b" * 64),
                             ("initial_state", {"data_sha256": "1" * 64})):
            changed = copy.deepcopy(candidate)
            changed[0][field] = value
            compare(reference, changed, 2, "header mismatch: " + field)
        for field, value in (("pc", True), ("upper", -1), ("step", True)):
            changed = copy.deepcopy(candidate)
            changed[1][field] = value
            compare(reference, changed, 2, "invalid")
        for field, value in (("vf", [[0, 0, 0, -1]] * 32), ("vi", [0] * 31),
                             ("data_sha256", "z" * 64)):
            changed = copy.deepcopy(candidate)
            changed[1]["state"][field] = value
            compare(reference, changed, 2, field)
        changed = copy.deepcopy(candidate)
        del changed[1]["state"]["vi_backup_cycles"]
        compare(reference, changed, 2, "missing state fields")
        # Native strict format restrictions are deliberately stronger than
        # the permissive Python reader on noncanonical architectural data.
        for field, value in (("vi", [False] * 32), ("running", 1), ("cycle", 1.0), ("m_bit", 2)):
            changed = copy.deepcopy(candidate)
            changed[1]["state"][field] = value
            write(left, reference)
            write(right, changed)
            actual, _ = run()
            assert actual.returncode == 2 and not actual.stdout, actual
        write(right, candidate)
        for suffix in (b"\n{", b'\n{"kind":"step","kind":"step"}',
                       b"\n" + b" " * (1024 * 1024 + 1)):
            write(left, reference)
            left.write_bytes(left.read_bytes() + suffix)
            actual, _ = run()
            assert actual.returncode == 2 and not actual.stdout, actual
    print("VU0 architectural trace differential passed")


if __name__ == "__main__":
    main()
