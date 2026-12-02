"""Exercise the production EE object emitter using real lowering fixtures."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import struct
import sys
import tempfile

inventory, runtime, converter = (Path(value).resolve() for value in sys.argv[1:4])
clang = sys.argv[4]
windows = sys.platform == "win32"
cxx = str(Path(clang).resolve().with_name("clang++.exe")) if windows else "c++"
link_flags = (["--rtlib=compiler-rt", "-fms-runtime-lib=dll", "-fuse-ld=lld",
               "-Wl,/STACK:8388608"] if windows else ["-pthread", "-ldl"])
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools_r5900"))
from ee_ownership_binary import coff_file_payload
emitter = root / "tools_r5900" / "verify_ir.py"
driver = Path(__file__).with_name("ee_driver.cpp")
include = root / "r5900" / "include"
cases = {
    "scalar": "guest_scalar_specialize_test",
    "control": "guest_alu_count_run",
    "checked-add": "guest_checked_exception_test",
    "cop1-matrix_chain": "guest_fpu_compare_test",
    "mmi-o0": "guest_mmi_transfer_test",
    "vu0-lqc2_vf6": "guest_vu0_transfer_test",
}


def run(*args):
    subprocess.run([str(arg) for arg in args], check=True, timeout=180)


def refuse(*args):
    result = subprocess.run([str(arg) for arg in args], capture_output=True, text=True)
    assert result.returncode != 0, result.stdout
    return result.stderr


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


with tempfile.TemporaryDirectory(prefix="ee-production-c23-") as temp:
    work = Path(temp)
    inputs = [inventory / (name + ".ll") for name in cases]
    common = [sys.executable, emitter, *inputs, "--emit-opt=2"]
    native, c23 = work / "native", work / "c23"
    options = [f"--llvm-to-c={converter}", f"--clang={clang}"]
    run(*common, f"--emit-dir={native}")
    run(*common, f"--emit-dir={c23}", *options, "--jobs=2")
    a = json.loads((native / "objects.json").read_text())
    b = json.loads((c23 / "objects-c23.json").read_text())
    assert a["complete"] and b["complete"] and b["backend"] == "c23"
    assert a["object_count"] == b["object_count"] == len(cases)
    assert b["converter_sha256"] == digest(converter)
    assert b["workers"] == 2 and b["target_data_layout"]
    assert a["target_triple"] == b["target_triple"]
    if windows:
        assert "windows-msvc" in b["target_triple"], b["target_triple"]
        assert "-fms-runtime-lib=dll" in b["compiler_flags"]
        assert "-mno-incremental-linker-compatible" in b["compiler_flags"]
    assert len(b["runtime_abi_sha256"]) == len(b["compiler_headers_sha256"]) == 64
    serial = work / "serial"
    run(*common, f"--emit-dir={serial}", *options)
    s = json.loads((serial / "objects-c23.json").read_text())
    assert s["workers"] == 1
    for x, y in zip(b["objects"], s["objects"], strict=True):
        for key in ("ir_sha256", "c_sha256", "sha256", "defined_symbols"):
            assert x[key] == y[key], (x["object"], key, x[key], y[key])
        if windows:
            for folder in (c23, serial):
                data = (folder / x["object"]).read_bytes()
                timestamp_offset = 8 if data[:4] == b"\0\0\xff\xff" else 4
                assert struct.unpack_from("<I", data, timestamp_offset)[0] == 0, x["object"]
    for row_a, row_b in zip(a["objects"], b["objects"]):
        for key in ("input", "object", "ir_sha256", "defined_symbols"):
            assert row_a[key] == row_b[key], key
        assert digest(c23 / row_b["c_source"]) == row_b["c_sha256"]
        assert digest(c23 / row_b["object"]) == row_b["sha256"]
        assert digest(c23 / row_b["input"]) == row_b["ir_sha256"]
        if windows:
            for folder in (native, c23):
                sections = coff_file_payload((folder / row_b["object"]).read_bytes())
                assert sections["executable_payload"] > 0, row_b["object"]
        name = Path(row_b["object"]).stem
        transcripts = []
        for label, folder in (("llvm", native), ("c23", c23)):
            exe = work / (f"{name}-{label}" + (".exe" if windows else ""))
            run(cxx, "-std=c++23", "-O2", "-I", include, "-I", include / "ee",
                "-I", root / "r5900" / "src" / "runtime",
                f"-DLLVM_TO_C_GUEST={cases[name]}", driver, folder / row_b["object"],
                runtime, *link_flags, "-o", exe)
            transcripts.append(subprocess.check_output([str(exe), name], timeout=60))
        assert len(transcripts[0].splitlines()) == 1024
        assert transcripts[0] == transcripts[1], name
    receipt = c23 / "objects-c23.json"
    before = digest(receipt)
    assert "refuses" in refuse(*common, f"--emit-dir={c23}")
    assert "fresh" in refuse(*common, f"--emit-dir={c23}", *options)
    assert "fresh" in refuse(*common, f"--emit-dir={native}", *options)
    assert digest(receipt) == before
    assert not (c23 / "objects.json").exists()
    failed = work / "failed"
    bad_tool = str(work / "missing-tool.exe") if windows else "/usr/bin/false"
    refuse(*common, f"--emit-dir={failed}", f"--llvm-to-c={bad_tool}", f"--clang={clang}")
    assert not failed.exists()
    refuse(*common, f"--emit-dir={failed}", f"--llvm-to-c={converter}", f"--clang={bad_tool}")
    assert not failed.exists()
    refuse(*common, f"--emit-dir={failed}", *options, "--incremental")
    assert not failed.exists()
    # C23 generations never mutate the previous inventory, even on failure.
    prior = work / "reused"
    run(*common, f"--emit-dir={prior}", *options, "--incremental", f"--reuse-c23={c23}")
    reused = json.loads((prior / "objects-c23.json").read_text())
    assert reused["reused_objects"] == len(cases)
    assert reused["previous_manifest_sha256"] == before
    for x, y in zip(b["objects"], reused["objects"], strict=True):
        assert all(x[key] == y[key] for key in ("sha256", "c_sha256", "ir_sha256"))
    assert digest(receipt) == before

    # Rebuild only a corrupt cached object in the next generation.
    damaged = prior / reused["objects"][0]["object"]
    damaged.write_bytes(b"corrupt")
    repaired = work / "repaired"
    run(*common, f"--emit-dir={repaired}", *options, "--incremental", f"--reuse-c23={prior}")
    fixed = json.loads((repaired / "objects-c23.json").read_text())
    assert fixed["reused_objects"] == len(cases) - 1
    assert digest(repaired / fixed["objects"][0]["object"]) == fixed["objects"][0]["sha256"]
    assert damaged.read_bytes() == b"corrupt"

    # Incremental compilation must detect changed IR, not just unchanged names.
    copied_ir = work / "changed.ll"
    copied_ir.write_text("define i32 @changed() { ret i32 1 }\n")
    first = work / "first"
    run(sys.executable, emitter, copied_ir, "--emit-opt=2", f"--emit-dir={first}", *options)
    copied_ir.write_text("define i32 @changed() { ret i32 2 }\n")
    changed = work / "changed"
    run(sys.executable, emitter, copied_ir, "--emit-opt=2", f"--emit-dir={changed}",
        *options, "--incremental", f"--reuse-c23={first}")
    assert json.loads((changed / "objects-c23.json").read_text())["reused_objects"] == 0

    # Append new production IR without replacing any prior entry.
    extra = inventory / "checked-dadd-delay.ll"
    appended = work / "appended"
    append = [sys.executable, emitter, extra, "--emit-opt=2", *options,
              "--incremental", "--append-only"]
    run(*append, f"--emit-dir={appended}", f"--reuse-c23={c23}", "--jobs=3")
    expanded = json.loads((appended / "objects-c23.json").read_text())
    assert expanded["reused_objects"] == len(cases)
    assert expanded["object_count"] == len(cases) + 1
    assert "stale or corrupt" in refuse(*append, f"--emit-dir={failed}", f"--reuse-c23={prior}")
    assert not failed.exists()
    assert "cannot replace" in refuse(*common, f"--emit-dir={failed}", *options,
                                     "--incremental", "--append-only", f"--reuse-c23={c23}")
    assert not failed.exists()
    assert "identity mismatch" in refuse(*common, "--emit-opt=1", f"--emit-dir={failed}",
                                         *options, "--incremental", f"--reuse-c23={c23}")
    assert not failed.exists()
    assert "native or ambiguous" in refuse(*common, f"--emit-dir={failed}", *options,
                                            "--incremental", f"--reuse-c23={native}")
    assert not failed.exists()
    # A valid cached prefix plus unsupported new IR must publish nothing.
    unsupported = work / "unsupported.ll"
    unsupported.write_text("define float @unsupported(float %x) { ret float %x }\n")
    refuse(sys.executable, emitter, unsupported, "--emit-opt=2", *options,
           "--incremental", "--append-only", f"--reuse-c23={c23}", f"--emit-dir={failed}", "--jobs=2")
    assert not failed.exists()
    assert digest(receipt) == before

    # A compiler header change at an unchanged include path invalidates reuse.
    headers = work / "headers"
    headers.mkdir()
    header = headers / "stdbool.h"
    header.write_text("#include_next <stdbool.h>\n#define CACHE_PROBE 1\n")
    original_cpath = os.environ.get("CPATH")
    os.environ["CPATH"] = str(headers)
    try:
        header_first = work / "header-first"
        run(sys.executable, emitter, copied_ir, "--emit-opt=2",
            f"--emit-dir={header_first}", *options)
        header.write_text("#include_next <stdbool.h>\n#define CACHE_PROBE 2\n")
        assert "identity mismatch" in refuse(
            sys.executable, emitter, copied_ir, "--emit-opt=2", f"--emit-dir={failed}",
            *options, "--incremental", f"--reuse-c23={header_first}")
        assert not failed.exists()
    finally:
        if original_cpath is None:
            os.environ.pop("CPATH", None)
        else:
            os.environ["CPATH"] = original_cpath
print("EE production object emission: 6 modules, 6144 differential cases, atomic refusal PASS")
print("EE C23 generations: verified reuse, repair, append, identity and failure isolation PASS")
