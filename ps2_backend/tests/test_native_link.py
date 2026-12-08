"""Link native guest objects with the actual R5900 data-dispatch runtime."""
import ctypes
import hashlib
import json
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_legacy_runtime_cache(root, compiler):
    # Use the actual legacy cache and actual compiler, but keep the fixture
    # source independent of the currently pinned R5900 implementation.
    from unittest.mock import patch

    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
    from link_native_objects import cached_runtime_objects

    source = root / "legacy runtime source"
    runtime = source / "src/runtime"
    runtime.mkdir(parents=True)
    headers = [runtime / "ee_vu0_micro_decode.h",
               runtime / "ee_vu1_helper_ir.h"]
    for index, header in enumerate(headers):
        header.write_bytes(f"#define VU_VALUE_{index} {index + 1}\n".encode("ascii"))
    unit = runtime / "fixture.cpp"
    unit.write_text(
        '#include "ee_vu0_micro_decode.h"\n'
        '#include "ee_vu1_helper_ir.h"\n'
        'extern "C" int vu_cache_fixture() { return VU_VALUE_0 + VU_VALUE_1; }\n',
        encoding="utf-8",
    )
    output = root / "legacy runtime output"
    manifest = output.parent / (output.name + ".runtime-cache") / "runtime-objects.json"

    def compile_or_reuse(expected_calls):
        # Wrap rather than replace the compiler invocation: every cache
        # miss must produce a real object through the production helper.
        with patch("link_native_objects.subprocess.run", wraps=subprocess.run) as run:
            objects = cached_runtime_objects(output, [unit], source, str(compiler),
                                             [], ["-std=c++23", "-O1"])
        assert run.call_count == expected_calls
        assert len(objects) == 1
        receipt = json.loads(manifest.read_text(encoding="utf-8"))
        object_hash = digest(objects[0])
        assert receipt["objects"] == [{"path": objects[0].name, "sha256": object_hash}]
        return objects[0], receipt["key"], object_hash

    original_object, original_key, original_hash = compile_or_reuse(1)
    assert compile_or_reuse(0) == (original_object, original_key, original_hash)
    for index, header in enumerate(headers):
        original = header.read_bytes()
        # Normalized line endings must not cause redundant compilation.
        header.write_bytes(original.replace(b"\n", b"\r\n"))
        assert compile_or_reuse(0) == (original_object, original_key, original_hash)

        header.write_bytes(f"#define VU_VALUE_{index} {index + 11}\n".encode("ascii"))
        changed_object, changed_key, changed_hash = compile_or_reuse(1)
        assert changed_object == original_object
        assert changed_key != original_key and changed_hash != original_hash
        assert compile_or_reuse(0) == (changed_object, changed_key, changed_hash)

        header.write_bytes(original)
        restored_object, restored_key, restored_hash = compile_or_reuse(1)
        assert restored_object == original_object and restored_key == original_key
        # Object bytes need not be deterministic across compiler invocations.
        original_hash = restored_hash
        assert compile_or_reuse(0) == (original_object, original_key, original_hash)

    original_object.write_bytes(b"corrupted runtime object")
    repaired_object, repaired_key, repaired_hash = compile_or_reuse(1)
    assert repaired_object == original_object and repaired_key == original_key
    assert repaired_hash != hashlib.sha256(b"corrupted runtime object").hexdigest()
    assert compile_or_reuse(0) == (repaired_object, repaired_key, repaired_hash)
    print("legacy VU header runtime cache compile/reuse passed")


def prepare_native_cache_source(root, original):
    # Never change the checkout, even if the test is interrupted. On the
    # original pin, supply the private headers that C6 will introduce.
    source = root / "native runtime source"
    shutil.copytree(original / "include", source / "include")
    shutil.copytree(original / "src", source / "src")
    runtime = source / "src/runtime"
    used = runtime / "ee_vu0_micro_decode.h"
    unused = runtime / "ee_vu1_helper_ir.h"
    assert used.exists() == unused.exists(), "incomplete private VU header inventory"
    if not used.exists():
        revision = subprocess.check_output(
            ["git", "-C", str(original), "rev-parse", "HEAD"],
            text=True,
        ).strip()
        assert revision == "f1766b9ce3851f1471fb4dfb36668c4c5d3600aa", (
            "synthetic private VU headers are permitted only on the original C6 pin",
            revision,
        )
        print("native VU header fixture: synthetic pre-extraction headers", flush=True)
        used.write_bytes(b"#pragma once\n")
        unit = runtime / "ee_vu0.cpp"
        unit.write_bytes(unit.read_bytes() + b'\n#include "ee_vu0_micro_decode.h"\n')
        unused.write_bytes(b"#pragma once\n")
    else:
        print("native VU header fixture: actual extracted headers", flush=True)
    return source, used, unused


def verify_native_header_cache(root, source, used, unused, args, previous, old, code):
    def headers(receipt):
        return {Path(name).as_posix(): value
                for name, value in receipt["header_sha256"].items()}

    def rel(path):
        return path.relative_to(source).as_posix()

    old_headers = headers(old)
    previous_hash = digest(previous / "native-link.json")
    for header, invalidated in ((used, {"ee_vu0"}), (unused, set())):
        raw = header.read_bytes()
        assert old_headers[rel(header)] == digest(header)
        # A syntactically valid, harmless statement must alter the
        # preprocessed input if and only if the header is included.
        header.write_bytes(raw + b"\nstatic_assert(41 + 1 == 42);\n")
        try:
            dest = root / (header.stem + " changed")
            result = subprocess.run([*args, str(dest), str(previous), previous_hash],
                                    capture_output=True, encoding="utf-8", errors="replace")
            assert result.returncode == 0, (result.stdout, result.stderr)
            receipt = json.loads(result.stdout)
            assert receipt == json.loads((dest / "native-link.json").read_text())
            assert receipt["compile_identity"] == old["compile_identity"]
            assert receipt["source_sha256"] == old["source_sha256"]
            assert receipt["batch_sha256"] == old["batch_sha256"]
            assert headers(receipt) == dict(old_headers, **{rel(header): digest(header)})
            assert digest(header) != old_headers[rel(header)]
            objects = receipt["runtime_objects"]
            assert set(objects) == set(old["runtime_objects"])
            assert receipt["reused_runtime_objects"] == len(objects) - len(invalidated)
            for key, row in objects.items():
                prior = old["runtime_objects"][key]
                obj = dest / row["object"]
                assert digest(obj) == row["sha256"] and obj.stat().st_size == row["size_bytes"]
                if key in invalidated:
                    assert not row["reused"]
                    assert row["identity"]["preprocessed_sha256"] != prior["identity"]["preprocessed_sha256"]
                else:
                    assert row["reused"] and row["identity"] == prior["identity"]
                    assert row["sha256"] == prior["sha256"]
            library = dest / receipt["library"]
            assert digest(library) == receipt["library_sha256"]
            subprocess.run([sys.executable, "-c", code, str(library)], check=True)
        finally:
            header.write_bytes(raw)
        assert digest(header) == old_headers[rel(header)]
        assert digest(previous / "native-link.json") == previous_hash
    print("native per-object VU header invalidation and unrelated reuse passed")


def verify_native_header_failure(root, used, args, previous, old, code):
    # A changed included header must not silently reuse the old object
    # when its new preprocessed contents cannot compile.
    receipt_path = previous / "native-link.json"
    previous_hash = digest(receipt_path)
    prior_files = {path: digest(path) for path in (
        receipt_path, previous / old["library"],
        *(previous / row["object"] for row in old["runtime_objects"].values()),
    )}
    raw = used.read_bytes()
    failed = root / "native header compile failure"
    used.write_bytes(raw + b'\nstatic_assert(false, "C6_NATIVE_CACHE_HEADER_REFUSAL");\n')
    try:
        result = subprocess.run([*args, str(failed), str(previous), previous_hash],
                                capture_output=True, encoding="utf-8", errors="replace")
        assert result.returncode == 1, (result.stdout, result.stderr)
        assert not result.stdout.strip()
        assert "native link command" in result.stderr
        assert "C6_NATIVE_CACHE_HEADER_REFUSAL" in result.stderr
        assert not failed.exists()
        assert all(digest(path) == value for path, value in prior_files.items())
    finally:
        used.write_bytes(raw)

    # Restoring the exact input must make the original generation reusable
    # without any cache reset or repair of the previously published files.
    restored = root / "native header restored"
    result = subprocess.run([*args, str(restored), str(previous), previous_hash],
                            capture_output=True, encoding="utf-8", errors="replace")
    assert result.returncode == 0, (result.stdout, result.stderr)
    receipt = json.loads(result.stdout)
    assert receipt == json.loads((restored / "native-link.json").read_text())
    for field in ("compile_identity", "source_sha256", "header_sha256", "batch_sha256"):
        assert receipt[field] == old[field]
    assert receipt["reused_runtime_objects"] == len(old["runtime_objects"]) == 7
    assert set(receipt["runtime_objects"]) == set(old["runtime_objects"])
    for key, row in receipt["runtime_objects"].items():
        prior = old["runtime_objects"][key]
        assert row["reused"] and row["identity"] == prior["identity"]
        assert row["sha256"] == prior["sha256"] == digest(restored / row["object"])
    library = restored / receipt["library"]
    assert digest(library) == receipt["library_sha256"]
    subprocess.run([sys.executable, "-c", code, str(library)], check=True)
    assert all(digest(path) == value for path, value in prior_files.items())
    print("native header compile failure and restored cache reuse passed")


def main():
    cli = Path(sys.argv[1]).resolve()
    # Keep the clang++ spelling: resolving the symlink to clang loses C++ mode.
    compiler = Path(sys.argv[2]).absolute()
    source = Path(sys.argv[3]).resolve()
    with tempfile.TemporaryDirectory(prefix="native-link-") as temp:
        root = Path(temp).resolve()
        verify_legacy_runtime_cache(root, compiler)
        source, used_header, unused_header = prepare_native_cache_source(root, source)
        ir = root / "ir with spaces"
        ir.mkdir()
        metadata = ir / "ee_functions.json"
        functions = []
        for name, value, pc in (("guest_a", 17, 0x1000), ("guest_b", 29, 0x2000)):
            path = ir / (name + ".ll")
            path.write_text(f"define i32 @{name}(ptr %cpu, ptr %runtime) {{ ret i32 {value} }}\n")
            functions.append({"host_symbol": name, "ir_path": path.name,
                              "vaddr": pc, "block_pcs": [pc, pc + 4]})
        metadata.write_text(json.dumps({"functions": functions, "entry_point": 0x1000,
                                        "function_count": len(functions)}))
        manifest = ir / "inputs.json"
        manifest.write_text(json.dumps([fn["ir_path"] for fn in functions]))
        batch = root / "batch with spaces"
        subprocess.run([str(cli), "emit-batch", str(manifest), str(batch), "2", "2"], check=True)
        receipt_hash = digest(batch / "native-batch.json")
        dest = root / "link with spaces"
        args = [str(cli), "link-batch", str(metadata), str(batch), receipt_hash, str(source), str(compiler)]
        result = subprocess.run([*args, str(dest)], capture_output=True, encoding="utf-8", errors="replace")
        assert result.returncode == 0, (result.stdout, result.stderr)
        receipt = json.loads(result.stdout)
        assert receipt == json.loads((dest / "native-link.json").read_text())
        library = dest / receipt["library"]
        assert receipt["library_sha256"] == digest(library)
        assert receipt["function_count"] == 2 and not receipt["runtime_launch_allowed"]
        assert receipt["reused_runtime_objects"] == 0 and len(receipt["runtime_objects"]) == 7
        # Test real runtime export signatures and ownership lookups in a
        # separate process, so Windows can remove the DLL afterwards.
        code = """
import ctypes, sys
lib = ctypes.CDLL(sys.argv[1])
run = lib.ee_game_run
resolve = lib.ee_game_resolve_entry
resolve.argtypes = [ctypes.c_uint32]
resolve.restype = ctypes.c_void_p
owner = lib.ee_game_resolve_owner
owner.argtypes = [ctypes.c_uint32, ctypes.c_void_p]
owner.restype = ctypes.c_uint32
entry = ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p)
for pc, value in ((0x1000, 17), (0x2000, 29)):
    addr = resolve(pc)
    assert addr and owner(pc, addr) == pc
    assert resolve(pc + 4) == addr
    assert entry(addr)(None, None) == value
assert not resolve(0x12345678)
"""
        subprocess.run([sys.executable, "-c", code, str(library)], check=True)
        prior_hash = digest(dest / "native-link.json")
        warm = root / "warm link"
        result = subprocess.run([*args, str(warm), str(dest), prior_hash],
                                capture_output=True, encoding="utf-8", errors="replace")
        assert result.returncode == 0, result.stderr
        warm_receipt = json.loads(result.stdout)
        assert warm_receipt["reused_runtime_objects"] == 7, warm_receipt
        for key, row in receipt["runtime_objects"].items():
            assert warm_receipt["runtime_objects"][key]["sha256"] == row["sha256"]
        subprocess.run([sys.executable, "-c", code, str(warm / warm_receipt["library"])], check=True)
        # A changed guest module needs a new batch and data table, but not
        # a new runtime compilation.
        (ir / "guest_a.ll").write_text("define i32 @guest_a(ptr %cpu, ptr %runtime) { ret i32 31 }\n")
        changed = root / "changed batch"
        subprocess.run([str(cli), "emit-batch", str(manifest), str(changed), "2", "2",
                        str(batch), receipt_hash], check=True)
        changed_hash = digest(changed / "native-batch.json")
        changed_link = root / "changed link"
        changed_args = [str(cli), "link-batch", str(metadata), str(changed), changed_hash,
                        str(source), str(compiler)]
        result = subprocess.run([*changed_args, str(changed_link), str(warm),
                                 digest(warm / "native-link.json")],
                                capture_output=True, encoding="utf-8", errors="replace")
        assert result.returncode == 0, result.stderr
        changed_receipt = json.loads(result.stdout)
        assert changed_receipt["reused_runtime_objects"] == 7
        subprocess.run([sys.executable, "-c", code.replace("(0x1000, 17)", "(0x1000, 31)"),
                        str(changed_link / changed_receipt["library"])], check=True)
        verify_native_header_cache(root, source, used_header, unused_header,
                                   changed_args, changed_link, changed_receipt,
                                   code.replace("(0x1000, 17)", "(0x1000, 31)"))
        verify_native_header_failure(root, used_header, changed_args, changed_link,
                                     changed_receipt,
                                     code.replace("(0x1000, 17)", "(0x1000, 31)"))
        row = next(iter(receipt["runtime_objects"].values()))
        prior_object = dest / row["object"]
        prior_object.write_bytes(b"bad")
        refused = subprocess.run([*changed_args, str(root / "bad prior"), str(dest), prior_hash],
                                 capture_output=True)
        assert refused.returncode != 0 and not (root / "bad prior").exists()
        refused = subprocess.run([*changed_args, str(root / "bad hash"), str(warm), "0" * 64],
                                 capture_output=True)
        assert refused.returncode != 0 and not (root / "bad hash").exists()
        refused = subprocess.run([*args, str(dest)], capture_output=True)
        assert refused.returncode != 0 and digest(library) == receipt["library_sha256"]
        obj = batch / "guest_a" / "guest_a.o"
        obj.write_bytes(b"bad")
        bad = root / "corrupted"
        refused = subprocess.run([*args, str(bad)], capture_output=True)
        assert refused.returncode != 0 and not bad.exists()
    print("real R5900 data-dispatch link and export/owner ABI passed")


if __name__ == "__main__":
    main()
