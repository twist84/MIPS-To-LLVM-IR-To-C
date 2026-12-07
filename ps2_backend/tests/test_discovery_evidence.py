"""Compare historical discovery attribution, with strict ledger identity checks."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from audit_ee_function_overlap import audit, runtime_evidence
from ee_discovery_evidence import load
from test_ir_overlap import module


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="discovery-evidence-") as temp:
        root = Path(temp).resolve()
        ir = root / "ir"
        ir.mkdir()
        (ir / "a.ll").write_bytes(module({0x1000: [0x1004], 0x1004: []}))
        (ir / "b.ll").write_bytes(module({0x1004: []}))
        (ir / "c.ll").write_bytes(module({0x2000: []}))
        (ir / "d.ll").write_bytes(module({0x3000: []}))
        meta = dict(function_count=4, discovered_entries=["0x1000", "0x4000"],
                    functions=[dict(vaddr=hex(pc), ir_path="C:\\old\\" + name, block_pcs=blocks)
                               for pc, name, blocks in [
                                   (0x1000, "a.ll", ["0x1000", "0x1004"]),
                                   (0x1004, "b.ll", ["0x1004"]),
                                   (0x2000, "c.ll", ["0x2000"]),
                                   (0x3000, "d.ll", ["0x3000"])]])
        snapshot = dict(entry_sources={"0x1000": ["entry"], "0x4000": []})
        elf = root / "game.elf"
        elf.write_bytes(b"fixture identity")
        ledger = dict(elf_sha256=hashlib.sha256(elf.read_bytes()).hexdigest(),
                      entries={"0x1004": ["runtime_cache_miss"], "0x6000": ["runtime_table_sibling"]})
        mp, sp, lp, log = [root / name for name in ("metadata.json", "snapshot.json", "ledger.json", "run.log")]
        for path, data in ((mp, meta), (sp, snapshot), (lp, ledger)):
            path.write_text(json.dumps(data), encoding="utf-8")
        log.write_bytes(b"auto-expand: compiling table sibling PC 0x2000\n"
                        b"auto-expand: guest-reached PC 0x1004\r\n"
                        b"live cache-miss: PC=0x1004 trailing\n"
                        b"auto-expand: compiling reachable PC 0x7000\n"
                        b"prefix live cache-miss: PC=0x3000\n")
        cmd = [str(cli), "ir-overlap", str(ir), str(mp), str(sp), str(elf), str(lp), str(log)]
        evidence = runtime_evidence([log])
        for pc, labels in load(lp, elf).items():
            evidence[pc].update(labels)
        expected = audit(sorted(ir.glob("*.ll")), metadata=meta, discovery=snapshot, runtime_sources=evidence)
        before = {p: p.read_bytes() for p in root.rglob("*") if p.is_file()}
        actual = json.loads(subprocess.run(cmd, capture_output=True, check=True).stdout)
        attribution = actual["discovery"]
        assert not attribution.pop("logs_elf_authenticated")
        assert {Path(row["path"]): row["sha256"] for row in attribution.pop("input_hashes")} == {
            p: hashlib.sha256(before[p]).hexdigest() for p in (mp, sp, elf, lp, log)}
        attribution.pop("limitations")
        reference = expected["discovery"].copy()
        reference.pop("limitations")
        assert attribution == reference, (attribution, reference)
        assert attribution["confirmed_runtime_misses_covered_by_other_modules"] == 1
        assert attribution["entries"]["0x2000"]["sources"] == ["runtime_table_sibling"]
        assert attribution["entries"]["0x3000"]["sources"] == ["nonstatic_inventory_unattributed"]
        for row in actual["module_details"]:
            reference = next(r for r in expected["module_details"] if r["module"] == row["module"])
            assert row == {k: reference[k] for k in row}
        assert {p: p.read_bytes() for p in root.rglob("*") if p.is_file()} == before
        no_evidence = json.loads(subprocess.run([*cmd[:4], "-", "-", "-"], capture_output=True,
                                                check=True).stdout)["discovery"]
        assert not no_evidence["static_source_snapshot_available"]
        assert no_evidence["confirmed_runtime_misses_covered_by_other_modules"] == 0

        def refuse(path, data):
            path.write_bytes(data)
            run = subprocess.run(cmd, capture_output=True)
            assert run.returncode != 0 and not run.stdout, run
            path.write_bytes(before[path])

        refuse(elf, b"different identity")
        refuse(sp, b'{"entry_sources":{"0x1000":[]}}')
        refuse(sp, b'{"entry_sources":{"0x1000":[],"0x01000":[],"0x4000":[]}}')
        refuse(log, b"live cache-miss: PC=0x100000000\n")
        bad = json.loads(before[mp])
        bad["functions"][0]["ir_path"] = "missing.ll"
        refuse(mp, json.dumps(bad).encode())
        assert subprocess.run([*cmd[:5], "-", str(lp)], capture_output=True).returncode != 0
    print("Discovery evidence differential passed")


if __name__ == "__main__":
    main()
