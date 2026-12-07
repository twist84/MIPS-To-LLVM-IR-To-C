"""Receipt-bound object accounting against the historical Python audit."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from audit_ee_function_overlap import audit, read_object_inventory
from ee_ownership_binary import executable_segments, native_executable_sections
from test_binary_accounting import coff, guest_elf, native_elf
from test_ir_overlap import module
import patch_cache_store as store


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="object-audit-") as temp:
        root = Path(temp).resolve()
        ir, objects = root / "ir", root / "objects"
        ir.mkdir()
        objects.mkdir()
        rows = []
        for name, text, binary in (
                ("a", module({0x1000: [0x1004], 0x1004: []}), coff("ordinary")),
                ("b", module({0x1004: []}), native_elf(True)),
                ("empty", b"", coff("bigobj"))):
            (ir / (name + ".ll")).write_bytes(text)
            (objects / (name + ".o")).write_bytes(binary)
            rows.append(dict(input="C:\\legacy\\" + name + ".ll", object=name + ".o",
                             ir_sha256=sha(text), sha256=sha(binary), size_bytes=len(binary)))
        receipt = dict(complete=True, objects=rows, object_count=len(rows),
                       input_module_count=len(rows), object_bytes=sum(r["size_bytes"] for r in rows))
        manifest = objects / "objects.json"
        manifest.write_text(json.dumps(receipt), encoding="utf-8")
        elf, library = root / "game.elf", root / "game.dll"
        elf.write_bytes(guest_elf())
        library.write_bytes(coff("pe"))
        cmd = [str(cli), "ir-object-audit", str(ir), str(manifest), str(elf), str(library)]
        before = {p: p.read_bytes() for p in root.rglob("*") if p.is_file()}
        sizes, native = read_object_inventory(manifest)
        reference = audit(sorted(ir.glob("*.ll")), sizes, native_sizes=native)
        actual = json.loads(subprocess.run(cmd, capture_output=True, check=True).stdout)
        assert actual["schema"] == "ps2-ee-ir-object-audit-v1"
        assert not actual["runtime_launch_allowed"]
        assert actual["object_manifest_sha256"] == sha(before[manifest])
        assert actual["aggregate_native_object_bytes"] == sum(sizes.values())
        assert actual["native_object_executable_bytes"] == sum(native.values())
        assert actual["native_bytes_per_unique_guest_instruction"] == sum(native.values()) / reference["unique_guest_pcs"]
        assert actual["original_elf_bytes"] == len(before[elf])
        assert actual["executable_elf_segment_bytes"] == executable_segments(before[elf])
        raw, virt = native_executable_sections(before[library])
        assert actual["linked_executable_section_bytes"] == raw
        assert actual["linked_executable_virtual_bytes"] == virt
        assert actual["linked_library_sha256"] == sha(before[library])
        assert actual["object_inventory"]["empty.ll"]["object_file_bytes"] == sizes["empty.o"]
        for row in actual["module_details"]:
            expected = next(r for r in reference["module_details"] if r["module"] == row["module"])
            assert row == {k: expected[k] for k in row}
        for top in (1, 2, 20):
            ranked = json.loads(subprocess.run([*cmd[:2], f"--top={top}", *cmd[2:]],
                                               capture_output=True, check=True).stdout)
            expected = audit(sorted(ir.glob("*.ll")), sizes, top=top, native_sizes=native)
            for key in ("largest_overlaps", "largest_native_modules", "largest_native_executable_modules"):
                assert ranked[key] == expected[key], (top, key)
            for key in ("aggregate_native_object_bytes", "native_object_executable_bytes",
                        "unique_guest_pcs", "object_inventory"):
                assert ranked[key] == actual[key]
        assert {p: p.read_bytes() for p in root.rglob("*") if p.is_file()} == before
        assert "linked_library_bytes" not in json.loads(subprocess.run(cmd[:4], check=True, capture_output=True).stdout)

        def refuse(path, data):
            path.write_bytes(data)
            result = subprocess.run(cmd, capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            path.write_bytes(before[path])

        bad = json.loads(before[manifest])
        bad["complete"] = False
        refuse(manifest, json.dumps(bad).encode())
        for field, value in (("object", "../a.o"), ("ir_sha256", "0" * 64),
                             ("sha256", "0" * 64), ("size_bytes", 1)):
            bad = json.loads(before[manifest])
            bad["objects"][0][field] = value
            refuse(manifest, json.dumps(bad).encode())
        refuse(ir / "a.ll", before[ir / "a.ll"] + b"\n")
        refuse(objects / "a.o", b"\x00" * len(before[objects / "a.o"]))
        for path in (objects / "unexpected.o", ir / "unexpected.ll", objects / "shared-modules.json"):
            path.write_bytes(b"{}")
            assert subprocess.run(cmd, capture_output=True).returncode != 0
            path.unlink()
        # Compact a copy into the existing matched-generation layout; compare
        # logical reports despite missing local IR/object files.
        arm = root / "generated" / "patches" / "TEST" / ("matched-" + "1" * 24) / "original"
        si, so = arm / "ir", arm / "objects"
        si.mkdir(parents=True)
        so.mkdir()
        for p in ir.glob("*.ll"):
            (si / p.name).write_bytes(p.read_bytes())
        for p in objects.iterdir():
            (so / p.name).write_bytes(p.read_bytes())
        metadata = dict(function_count=3, discovered_entries=["0x1000"],
                        functions=[dict(vaddr=hex(pc), ir_path=name + ".ll", block_pcs=blocks)
                                   for pc, name, blocks in ((0x1000, "a", ["0x1000", "0x1004"]),
                                                            (0x1004, "b", ["0x1004"]),
                                                            (0x2000, "empty", []))])
        mp = si / "ee_functions.json"
        mp.write_text(json.dumps(metadata), encoding="utf-8")
        scmd = [str(cli), "ir-object-audit", str(si), str(so / "objects.json"),
                str(elf), str(library), str(mp), "-", "-"]
        flat = json.loads(subprocess.run(scmd, capture_output=True, check=True).stdout)
        assert not flat["shared_inventory"]
        assert flat["discovery"]["entries"]["0x1004"]["earlier_inventory_modules_covering_pc"] == 1
        ranked_cmd = [*scmd[:2], "--top=1", *scmd[2:]]
        ranked_flat = json.loads(subprocess.run(ranked_cmd, capture_output=True, check=True).stdout)
        assert ranked_flat["largest_overlaps"][0]["discovery_sources"]
        ih = {p.name: sha(p.read_bytes()) for p in si.glob("*.ll")}
        oh = {p.name: sha(p.read_bytes()) for p in so.glob("*.o")}
        store.compact(si, ih, apply=True)
        store.compact(so, oh, apply=True)
        assert not list(si.glob("*.ll")) and not list(so.glob("*.o"))
        shared_before = {p: p.read_bytes() for p in arm.parent.parent.rglob("*") if p.is_file()}
        compact = json.loads(subprocess.run(scmd, capture_output=True, check=True).stdout)
        assert compact.pop("shared_inventory")
        flat.pop("shared_inventory")
        assert compact == flat
        ranked_compact = json.loads(subprocess.run(ranked_cmd, capture_output=True, check=True).stdout)
        assert ranked_compact.pop("shared_inventory")
        assert not ranked_flat.pop("shared_inventory")
        assert ranked_compact == ranked_flat
        assert {p: p.read_bytes() for p in arm.parent.parent.rglob("*") if p.is_file()} == shared_before
        blob = store.View(si).resolve("a.ll", ih["a.ll"])
        old = blob.read_bytes()
        blob.write_bytes(b"changed")
        assert subprocess.run(scmd, capture_output=True).returncode != 0
        blob.write_bytes(old)
        (si / "a.ll").write_bytes(b"wrong local duplicate")
        assert subprocess.run(scmd, capture_output=True).returncode != 0
        (si / "a.ll").unlink()
        marker = so / store.INDEX
        old = marker.read_bytes()
        marker.write_bytes(b"{}")
        assert subprocess.run(scmd, capture_output=True).returncode != 0
        marker.write_bytes(old)
    print("IR object audit differential passed")


if __name__ == "__main__":
    main()
