"""Differential EE profile accounting, independent of historical runner orchestration."""
import ast
import csv
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def oracle_functions():
    # Execute the original pure analysis definitions, not experiment runner
    # imports. Those historical orchestration dependencies are intentionally
    # absent in standalone backend CI.
    path = ROOT / "tools_r5900" / "ee_late_profile.py"
    tree = ast.parse(path.read_text(encoding="utf-8"))
    names = {"parse_u32", "owner_index", "parse_profile", "count_identity"}
    nodes = [n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name in names]
    assert len(nodes) == len(names)
    from types import SimpleNamespace
    def require(ok, message):
        if not ok:
            raise ValueError(message)
    scope = dict(csv=csv, hashlib=hashlib, json=json, Path=Path, re=re,
                 FIRST=35000000, LAST=39500000,
                 HEADER="pc,calls,dispatches,instructions,idle_charged,native_boundary_ns,nested_ns".split(","),
                 require=require, feedback=SimpleNamespace(
                     digest=lambda p: hashlib.sha256(p.read_bytes()).hexdigest()))
    scope["FIELDS"] = scope["HEADER"][1:]
    exec(compile(ast.Module(body=nodes, type_ignores=[]), str(path), "exec"), scope)
    return scope


def main():
    cli = Path(sys.argv[1]).resolve()
    oracle = oracle_functions()
    with tempfile.TemporaryDirectory(prefix="ee-pc-profile-") as temp:
        root = Path(temp).resolve()
        profile, log, meta = [root / p for p in ("profile.csv", "stderr.log", "functions.json")]
        metadata = {"function_count": 2, "functions": [
            {"vaddr": "0x2000", "ir_path": "ir/z.ll", "block_pcs": ["0x2000", "0x3000"]},
            {"vaddr": "0x1000", "ir_path": "ir/a.ll", "block_pcs": ["0x1000", "0x3000"]}]}
        meta.write_text(json.dumps(metadata), encoding="utf-8")
        # Non-sorted rows, shared PC with metadata-first owner (not lowest PC),
        # unresolved entry and zero-dispatch retry.
        rows = [
            ["0x3000", 2, 1, 7, 2, 100, 30],
            ["0x1000", 3, 3, 8, 0, 100, 10],
            ["0x4000", 1, 0, 2, 0, 20, 0],
            ["0x2000", 1, 1, 4, 1, 80, 0],
        ]
        def write_rows(values):
            with profile.open("w", encoding="ascii", newline="") as stream:
                writer = csv.writer(stream)
                writer.writerow(oracle["HEADER"])
                writer.writerows(values)

        def summary(values, nested):
            totals = [sum(r[i] for r in values) for i in range(1, 7)]
            return (f"EE profile: {len(values)} entry PCs, {totals[2]} guest instructions "
                    "(ranked by inclusive native boundary time; compilation excluded) "
                    f"idle_charged={totals[3]} nested_profile={int(nested)} "
                    f"nested_ns={totals[5]} native_ns={totals[4]}\r\n")

        cmd = [str(cli), "ee-pc-profile", str(profile), str(log), str(meta)]
        for nested in (True, False):
            data = [r if nested else [*r[:-1], 0] for r in rows]
            write_rows(data)
            log.write_bytes(summary(data, nested).encode("ascii"))
            before = {p: p.read_bytes() for p in (profile, log, meta)}
            args = [*cmd, "nested" if nested else "flat", "100", "105"]
            result = json.loads(subprocess.run(args, capture_output=True, check=True).stdout)
            expected = oracle["parse_profile"](profile, log.read_text(),
                oracle["owner_index"](metadata), 100, 105, nested_enabled=nested)
            for key, value in expected.items():
                assert result[key] == value, key
            assert result["schema"] == "ps2-ee-pc-profile-v1"
            assert not result["runtime_launch_allowed"]
            assert result["ambiguous_pcs"] == 1 and result["ambiguous_native_ns"] == 100
            assert result["unresolved_native_ns"] == 20
            assert result["metadata_sha256"] == hashlib.sha256(before[meta]).hexdigest()
            assert result["log_sha256"] == hashlib.sha256(before[log]).hexdigest()
            assert {p: p.read_bytes() for p in before} == before

        def refuse(path, data, args=None):
            before = path.read_bytes()
            path.write_bytes(data)
            result = subprocess.run(args or [*cmd, "flat", "100", "105"], capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            path.write_bytes(before)

        valid = profile.read_bytes()
        refuse(profile, valid.replace(b"calls,", b"wrong,", 1))
        refuse(profile, valid.replace(b"0x4000", b"0x3000", 1))
        refuse(profile, valid.replace(b"0x4000", b"0x4001", 1))
        refuse(profile, valid.replace(b"0x3000,2,", b"0x3000,-2,", 1))
        refuse(profile, valid.replace(b"0x3000,2,", b"0x3000,18446744073709551616,", 1))
        refuse(profile, valid.replace(b"0x3000,2,", b"0x3000,18446744073709551615,", 1))
        refuse(profile, valid.replace(b"0x3000,2,1,7,2,", b"0x3000,2,1,7,8,", 1))
        refuse(log, log.read_bytes() * 2)
        refuse(log, log.read_bytes().replace(b"native_ns=300", b"native_ns=301"))
        refuse(log, b"no profile summary")
        refuse(meta, json.dumps({**metadata, "function_count": 3}).encode())
        for args in ([*cmd, "nested", "100", "105"], [*cmd, "flat", "100", "10000"],
                     [*cmd, "flat", "105", "100"], [*cmd, "unknown"]):
            result = subprocess.run(args, capture_output=True)
            assert result.returncode != 0 and not result.stdout
        # Count identity excludes measured timing, but not guest counts.
        old = json.loads(subprocess.run([*cmd, "flat", "100", "105"],
                                         capture_output=True, check=True).stdout)
        changed = [list(r) for r in data]
        changed[0][5] += 9
        write_rows(changed)
        log.write_bytes(summary(changed, False).encode())
        new = json.loads(subprocess.run([*cmd, "flat", "100", "105"],
                                         capture_output=True, check=True).stdout)
        assert old["count_identity"] == new["count_identity"]
        assert old["totals"]["native_boundary_ns"] != new["totals"]["native_boundary_ns"]
    print("EE PC profile differential passed")


if __name__ == "__main__":
    main()
