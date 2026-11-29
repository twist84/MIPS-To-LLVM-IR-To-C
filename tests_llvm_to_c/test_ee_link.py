"""Exercise real ELF discovery, emission, production link and dispatch."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

recomp, converter = (Path(value).resolve() for value in sys.argv[1:3])
clang = sys.argv[3]
root = Path(__file__).resolve().parents[1]
emitter = root / "tools_r5900" / "verify_ir.py"
linker = root / "tools_r5900" / "link_native_objects.py"
driver = Path(__file__).with_name("ee_link_driver.cpp")
include = root / "r5900" / "include"
sys.path.insert(0, str(root / "tests_r5900" / "tools"))
from test_recomp_discovery_cache import make_elf


def run(*args):
    subprocess.run([str(arg) for arg in args], check=True, timeout=240)


def refuse(*args):
    result = subprocess.run([str(arg) for arg in args], capture_output=True, text=True,
                            timeout=240)
    assert result.returncode != 0, result.stdout
    return result.stderr


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


with tempfile.TemporaryDirectory(prefix="ee-production-link-") as temp:
    work = Path(temp)
    elf = work / "fixture.elf"
    make_elf(elf)
    image = bytearray(elf.read_bytes())
    # Save the caller's RA, invoke the discovered callee, and restore RA.
    for offset, word in (
        (0x108, 0x03e08021),  # addu s0,ra,zero
        (0x10c, 0x0c040010),  # jal 0x00100040
        (0x110, 0x24840001),  # addiu a0,a0,1 (delay)
        (0x114, 0x00441021),  # addu v0,v0,a0
        (0x118, 0x0200f821),  # addu ra,s0,zero
        (0x11c, 0x03e00008),  # jr ra
        (0x120, 0x24420001),  # addiu v0,v0,1 (delay)
    ):
        struct.pack_into("<I", image, offset, word)
    elf.write_bytes(image)
    ir = work / "ir"
    run(recomp, elf, ir)
    metadata = ir / "ee_functions.json"
    functions = json.loads(metadata.read_text())["functions"]
    assert len(functions) >= 2
    assert {0x100008, 0x100040} <= {int(str(row["vaddr"]), 0) for row in functions}
    inputs = [Path(row["ir_path"]).resolve() for row in functions]
    assert len(set(inputs)) == len(inputs)
    common = [sys.executable, emitter, *inputs, "--emit-opt=2"]
    native, c23 = work / "native", work / "c23"
    run(*common, f"--emit-dir={native}")
    run(*common, f"--emit-dir={c23}", f"--llvm-to-c={converter}", f"--clang={clang}")
    a = json.loads((native / "objects.json").read_text())
    receipt = c23 / "objects-c23.json"
    b = json.loads(receipt.read_text())
    assert a["object_count"] == b["object_count"] == len(functions)
    for x, y in zip(a["objects"], b["objects"], strict=True):
        assert all(x[k] == y[k] for k in ("input", "ir_sha256", "defined_symbols"))
    exe = work / "dispatch"
    run("c++", "-std=c++23", "-O2", "-I", include, "-I", include / "ee",
        "-I", root / "r5900" / "src" / "runtime", driver, "-ldl", "-o", exe)
    for dispatch in ("chunked", "data"):
        outputs = []
        for backend, objects in (("llvm", native), ("c23", c23)):
            library = work / f"{backend}-{dispatch}" / "game.so"
            args = [sys.executable, linker, metadata, objects, library,
                    f"--backend={backend}"]
            if dispatch == "data":
                args.append("--data-dispatch")
            run(*args)
            linked = json.loads(library.with_suffix(".so.link.json").read_text())
            assert linked["complete"] and linked["backend"] == backend
            assert linked["library_sha256"] == digest(library)
            assert linked["function_count"] == len(functions)
            if backend == "c23":
                assert linked["object_manifest_sha256"] == digest(receipt)
                before = digest(library)
                assert "refuses" in refuse(sys.executable, linker, metadata, native, library)
                assert digest(library) == before
            outputs.append(subprocess.check_output([str(exe), str(library)], timeout=60))
        assert outputs[0] == outputs[1], dispatch
        assert len(outputs[0].splitlines()) == 64
    failed = work / "failed" / "game.so"
    assert "manifest not found" in refuse(sys.executable, linker, metadata, c23, failed)
    assert not failed.parent.exists()
    assert "manifest not found" in refuse(sys.executable, linker, metadata, native, failed,
                                         "--backend=c23")
    assert not failed.parent.exists()
    incompatible = dict(b, runtime_abi_sha256="0" * 64)
    receipt.write_text(json.dumps(incompatible))
    assert "runtime ABI" in refuse(sys.executable, linker, metadata, c23, failed,
                                   "--backend=c23")
    assert not failed.parent.exists()
    receipt.write_text(json.dumps(b))
    source = c23 / b["objects"][0]["c_source"]
    source.write_bytes(source.read_bytes() + b"\n/* tampered */\n")
    assert "digest mismatch" in refuse(sys.executable, linker, metadata, c23, failed,
                                       "--backend=c23")
    assert not failed.parent.exists()
    print(f"EE production linker: {len(functions)} discovered modules, "
          "128 dispatcher comparisons, atomic refusal PASS")
