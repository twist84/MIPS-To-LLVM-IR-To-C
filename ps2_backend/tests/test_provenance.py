"""Differential source identities and strict read-only cache verification."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
import run_game as reference


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0
    with tempfile.TemporaryDirectory(prefix="native-provenance-") as temp:
        root = Path(temp).resolve()
        source = root / "source"
        elf = root / "game.elf"
        recomp = root / "ee_recomp"
        elf.write_bytes(b"ELF\r\n")
        recomp.write_bytes(b"compiler")
        files = {
            "tools/run_game.py": b"runner\r\n",
            "tools/verify_ir.py": b"verify\n",
            "tools/shared_ee_ir.py": b"shared",
            "tools/link_native_objects.py": b"link",
            "tools/native_alu_certificate.py": b"certificate",
            "src/ee/ee_dispatcher.cpp": b"dispatch",
            "src/ee/recompiled_functions.cpp": b"map",
            "src/ee/decoder.cpp": b"decode",
            "src/tools/ee_recomp_main.cpp": b"frontend",
            "include/ee/guest.h": b"guest\r\nline\n",
            "src/architecture/scalar.h": b"scalar",
            "src/runtime/host.h": b"host\rbare",
            "src/runtime/binary.h": b"binary\0\r\n",
            "src/runtime/ee_vu_fmac4_ir.h": b"fmac",
        }
        for name, data in files.items():
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)

        common = [elf, recomp, source, source / "tools"]
        def invoke(command, args, ok=True):
            nonlocal count
            run = subprocess.run([str(cli), command, *map(str, args)],
                capture_output=True, encoding="utf-8", errors="replace")
            assert run.returncode == (0 if ok else 1), run
            count += 1
            if ok:
                return json.loads(run.stdout)
            assert not run.stdout, run

        def maps(cert="0"):
            with patch.dict(os.environ, {"PS2_NATIVE_ALU_CERTIFICATES": cert}):
                host = reference.translation_inputs(elf, recomp, source)
                guest = reference.ir_generation_inputs(elf, source, recomp)
            actual = invoke("source-fingerprints", [*common, cert])
            assert actual == {"host": host, "guest": guest,
                              "host_legacy": {k: sorted(v) for k, v in host.legacy.items()},
                              "guest_legacy": {k: sorted(v) for k, v in guest.legacy.items()}}
            return host, guest

        host, guest = maps()
        # Same source checkout, different translator builds: policy-enabled
        # guest provenance must not treat the binaries as interchangeable.
        policy_header = source / "include/ee/ee_fmac_policy.h"
        policy_header.write_bytes(b"policy-enabled source")
        policy_host, policy_guest = maps()
        assert policy_guest["arithmetic_translator_sha256"] == policy_host["ee_recomp"]
        recomp.write_bytes(b"different arithmetic translator")
        changed_host, changed_guest = maps()
        assert changed_guest["arithmetic_translator_sha256"] == changed_host["ee_recomp"]
        assert changed_guest != policy_guest
        assert not reference.shared_ir.matching_sources(policy_guest, changed_guest)
        try:
            reference.ir_generation_inputs(elf, source)
        except ValueError as error:
            assert "requires translator identity" in str(error)
        else:
            raise AssertionError("policy-enabled guest source accepted without translator")
        recomp.write_bytes(b"compiler")
        policy_header.unlink()
        assert maps() == (host, guest)
        maps("1")
        (source / "include/ee/guest.h").write_bytes(b"guest\nline\n")
        assert maps() == (host, guest)
        work = root / "work"
        ir = work / "ir"
        ir.mkdir(parents=True)
        module = ir / "a.ll"
        module.write_bytes(b"IR")
        metadata = ir / "ee_functions.json"
        metadata.write_text(json.dumps({"function_count": 1, "functions": [{"ir_path": "a.ll"}]}))
        library = work / "game-translated.dll"
        library.write_bytes(b"library")
        cache = work / "translation-cache.json"
        hashes = {"a.ll": reference.sha256_path(module)}
        snapshot = {"schema": reference.CACHE_SCHEMA, "inputs": host, "emit_opt": 0,
                    "ir_pipeline": None, "native_target": None,
                    "metadata_sha256": reference.sha256_path(metadata),
                    "library_sha256": reference.sha256_path(library),
                    "ir_sources": guest, "ir_hashes": hashes}
        def write(path, value):
            path.write_text(json.dumps(value), encoding="utf-8")
        write(cache, snapshot)
        args = [*common, "0", cache, metadata, library, "0"]
        reference.validate_cached_library_identity(cache, host, 0, metadata, library)
        expected = {"metadata_sha256": snapshot["metadata_sha256"], "library_sha256": snapshot["library_sha256"],
                    "ir_modules": 1, "shared_ir": False, "emit_opt": 0, "runtime_launch_allowed": False}
        assert invoke("verify-translation", args) == expected
        state = ir / ".shared-ir-provenance.json"
        reference.shared_ir.publish(metadata, guest, hashes)
        assert invoke("verify-translation", args) == dict(expected, shared_ir=True)
        before = {path: path.read_bytes() for path in (cache, metadata, module, library, state)}
        for path in (module, library, metadata, state):
            path.write_bytes(b"corruption")
            invoke("verify-translation", args, False)
            path.write_bytes(before[path])
        for key, value in (("emit_opt", 1), ("native_target", {}),
                           ("ir_hashes", {"a.ll": "0" * 64}), ("inputs", {}),
                           ("ir_sources", {})):
            write(cache, dict(snapshot, **{key: value}))
            invoke("verify-translation", args, False)
        # A mixed LF/CRLF historical byte hash cannot be inferred from
        # a later uniform checkout. Check that exact refusal against Python.
        mixed_hash = hashlib.sha256(files["include/ee/guest.h"]).hexdigest()
        current_host, current_guest = maps()
        invalid_host = dict(host, **{"include/ee/guest.h": mixed_hash})
        assert not reference.shared_ir.matching_sources(invalid_host, current_host)
        write(cache, dict(snapshot, inputs=invalid_host))
        invoke("verify-translation", args, False)
        legacy_host = {k: sorted(current_host.legacy[k])[0] if k in current_host.legacy else v
                       for k, v in current_host.items()}
        legacy_guest = {k: sorted(current_guest.legacy[k])[0] if k in current_guest.legacy else v
                        for k, v in current_guest.items()}
        assert reference.shared_ir.matching_sources(legacy_host, current_host)
        assert reference.shared_ir.matching_sources(legacy_guest, current_guest)
        write(cache, dict(snapshot, inputs=legacy_host, ir_sources=legacy_guest))
        assert invoke("verify-translation", args) == dict(expected, shared_ir=True)
        cache.write_bytes(before[cache])
        extra = ir / "extra.ll"
        extra.touch()
        invoke("verify-translation", args, False)
        extra.unlink()
        host_path = source / "src/runtime/host.h"
        host_path.write_bytes(b"changed host")
        new_host, new_guest = maps()
        assert new_host != host and new_guest == guest
        invoke("verify-translation", args, False)
        host_path.write_bytes(files["src/runtime/host.h"])
        # Both private VU headers belong to the host inventory, not EE
        # guest lowering. The legacy direct-runtime compiler also fingerprints
        # project headers, so neither addition nor modification may reuse
        # its old aggregate object-cache identity.
        from link_native_objects import runtime_cache_key
        runtime_sources = [source / "src/ee/ee_dispatcher.cpp",
                           source / "src/ee/recompiled_functions.cpp"]
        def runtime_key():
            return runtime_cache_key(runtime_sources, source, "test-c++", ["-std=c++23"])

        base_runtime = runtime_key()
        for helper_key in ("src/runtime/ee_vu1_helper_ir.h",
                           "src/runtime/ee_vu0_micro_decode.h"):
            helper = source / helper_key
            helper.write_bytes(b"private VU implementation\n")
            helper_host, helper_guest = maps()
            assert set(helper_host) == set(host) | {helper_key}
            assert all(helper_host[key] == value for key, value in host.items())
            assert helper_guest == guest
            added_runtime = runtime_key()
            assert added_runtime != base_runtime
            assert added_runtime.legacy.isdisjoint(base_runtime.legacy)
            invoke("verify-translation", args, False)

            helper.write_bytes(b"private VU implementation\r\n")
            assert maps() == (helper_host, helper_guest)
            assert runtime_key() == added_runtime

            helper.write_bytes(b"changed private VU implementation\n")
            changed_host, changed_guest = maps()
            assert changed_host[helper_key] != helper_host[helper_key]
            assert all(changed_host[key] == value for key, value in host.items())
            assert changed_guest == guest
            changed_runtime = runtime_key()
            assert changed_runtime not in (base_runtime, added_runtime)
            assert changed_runtime.legacy.isdisjoint(added_runtime.legacy | base_runtime.legacy)
            invoke("verify-translation", args, False)

            helper.unlink()
            assert maps() == (host, guest)
            restored_runtime = runtime_key()
            assert restored_runtime == base_runtime
            assert restored_runtime.legacy == base_runtime.legacy
            assert invoke("verify-translation", args) == dict(expected, shared_ir=True)
        (source / "include/ee/guest.h").write_bytes(b"changed guest")
        invoke("verify-translation", args, False)
        (source / "include/ee/guest.h").write_bytes(b"guest\nline\n")
        # A new translation unit under src/llvm is a guest lowering input,
        # even if it only relocates unchanged implementation text.
        lowering = source / "src/llvm/module_builder_optimize.cpp"
        lowering.parent.mkdir(parents=True, exist_ok=True)
        lowering.write_bytes(b"extracted optimiser\n")
        added_host, added_guest = maps()
        key = "src/llvm/module_builder_optimize.cpp"
        assert added_host == host
        assert set(added_guest) == set(guest) | {key}
        assert all(added_guest[name] == value for name, value in guest.items())
        invoke("verify-translation", args, False)
        # Authenticate the new source inventory, then refuse changed or
        # missing contents even though the existing IR bytes are unchanged.
        try:
            reference.shared_ir.publish(metadata, added_guest, hashes)
        except ValueError as error:
            assert "may only extend a verified function map" in str(error)
        else:
            raise AssertionError("existing receipt accepted a changed source inventory")
        assert state.read_bytes() == before[state]
        # A fresh synthetic generation requires a new receipt. Do not
        # migrate or replace an existing generation across source identities.
        state.unlink()
        write(cache, dict(snapshot, ir_sources=added_guest))
        reference.shared_ir.publish(metadata, added_guest, hashes)
        assert invoke("verify-translation", args) == dict(expected, shared_ir=True)
        lowering.write_bytes(b"changed optimiser\n")
        changed_host, changed_guest = maps()
        assert changed_host == host
        assert set(changed_guest) == set(added_guest)
        assert {name for name in added_guest if added_guest[name] != changed_guest[name]} == {key}
        invoke("verify-translation", args, False)
        lowering.unlink()
        assert maps() == (host, guest)
        invoke("verify-translation", args, False)
        cache.write_bytes(before[cache])
        state.write_bytes(before[state])
        invoke("verify-translation", [*args[:-1], "5"], False)
        assert invoke("verify-translation", args) == dict(expected, shared_ir=True)
        assert all(path.read_bytes() == raw for path, raw in before.items())
    print(f"native translation provenance: {count} cases passed")


if __name__ == "__main__":
    main()
