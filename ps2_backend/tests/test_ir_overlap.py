"""Compare cross-module coverage and closed-tail regions to the Python audit."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from audit_ee_function_overlap import audit


def module(blocks, extra=()):
    lines = ["define void @ee_fn_00001000(ptr %rt) {",
             "  switch i32 %pc, label %dispatch_unknown ["]
    lines.extend(f"    i32 {pc}, label %bb_{hex(pc)}" for pc in blocks)
    lines.append("  ]")
    for pc, targets in blocks.items():
        lines.extend([f"bb_{hex(pc)}:", f"  ; {hex(pc)}: nop"])
        if targets:
            lines.append("  br " + ", ".join(f"label %bb_{hex(t)}" for t in targets))
    lines.extend(f"  ; {hex(pc)}: extra" for pc in extra)
    lines.append("}")
    return "\n".join(lines).encode()


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="ir-overlap-") as temp:
        root = Path(temp).resolve()
        cmd = [str(cli), "ir-overlap", str(root)]
        assert subprocess.run(cmd, capture_output=True).returncode != 0
        fixtures = {
            "a.ll": module({0x1000: [0x1004], 0x1004: []}, [0x1004]),
            "b.ll": module({0x1000: [0x1004], 0x1004: []}, [0x1004]),
            "c.ll": module({0x1000: [0x1004], 0x1004: [], 0x2000: []}, [0x2004]),
            "d.ll": module({0x1004: [], 0x3000: []}),
            "e.ll": module({0x4000: []}, [0x1000]),
            "f.ll": module({0x5000: [0x5004, 0x5008], 0x5004: [], 0x5008: [0x5008]}),
            "g.ll": module({0x5000: [0x5004, 0x5008], 0x5004: [], 0x5008: [0x5008]}),
            "h.ll": module({0x6000: [0x6004], 0x6004: [0x6000]}),
            "i.ll": module({0x6000: [0x6004], 0x6004: [0x6000]}),
            "empty.ll": b"",
            "ignored.txt": b"not IR",
        }
        for name, data in fixtures.items():
            (root / name).write_bytes(data)
        paths = sorted(root.glob("*.ll"))
        expected = audit(paths, top=100)
        actual = json.loads(subprocess.run(cmd, check=True, capture_output=True).stdout)
        assert actual.pop("schema") == "ps2-ee-ir-overlap-v1"
        assert not actual.pop("runtime_launch_allowed")
        assert actual.pop("ir_hashes") == {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in paths}
        tails = actual.pop("shared_tail_regions")
        for row in tails:
            row["block_starts"] = list(map(hex, row["block_starts"]))
        key = lambda row: (row["modules"], row["block_starts"])
        assert sorted(tails, key=key) == sorted(expected["largest_shared_tail_regions"], key=key)
        assert tails, "positive shared-tail control"
        assert all(row["modules"] not in (["f.ll", "g.ll"], ["h.ll", "i.ll"]) for row in tails)
        for row in actual.pop("module_details"):
            reference = next(r for r in expected["module_details"] if r["module"] == row["module"])
            assert row == {k: reference[k] for k in row}
        for key, value in actual.items():
            assert value == expected[key], (key, value, expected[key])
        for top in (1, 2, 3, 20, 1000):
            ranked = json.loads(subprocess.run([*cmd[:2], f"--top={top}", *cmd[2:]],
                                               check=True, capture_output=True).stdout)
            oracle = audit(paths, top=top)
            assert ranked["rank_limit"] == top and "shared_tail_regions" not in ranked
            for key in ("largest_overlaps", "largest_native_modules",
                        "largest_native_executable_modules", "largest_shared_tail_regions",
                        "largest_shared_terminal_blocks", "most_duplicated_pcs"):
                rows = ranked[key]
                for row in rows:
                    if "pc" in row:
                        row["pc"] = hex(row["pc"])
                    if "block_starts" in row:
                        row["block_starts"] = list(map(hex, row["block_starts"]))
                assert rows == oracle[key], (top, key, rows, oracle[key])
            for key, value in actual.items():
                assert ranked[key] == value, (top, key)
            assert ranked["cross_module_excess_pc_percent"] == oracle["cross_module_excess_pc_percent"]
        for value in ("", "0", "-1", "1001", "2x", "999999999999999999999999"):
            invalid = subprocess.run([*cmd[:2], f"--top={value}", *cmd[2:]], capture_output=True)
            assert invalid.returncode != 0 and not invalid.stdout
        assert {p.name: p.read_bytes() for p in root.iterdir()} == fixtures
        (root / "bad.ll").mkdir()
        assert subprocess.run(cmd, capture_output=True).returncode != 0
    print("EE IR overlap differential passed")


if __name__ == "__main__":
    main()
