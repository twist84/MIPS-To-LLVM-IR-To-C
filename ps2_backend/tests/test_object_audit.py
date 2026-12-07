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
    print("IR object audit differential passed")


if __name__ == "__main__":
    main()
