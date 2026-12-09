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
windows = sys.platform == "win32"
link_only = sys.argv[4:] == ["--link-only"]
if sys.argv[4:] and not link_only:
    raise SystemExit("optional test mode must be --link-only")
cxx = str(Path(clang).resolve().with_name("clang++.exe")) if windows else "c++"
link_flags = (["--rtlib=compiler-rt", "-fms-runtime-lib=dll", "-fuse-ld=lld",
               "-Wl,/STACK:8388608"] if windows else ["-ldl"])
lib_name = "game.dll" if windows else "game.so"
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


def test_cache_generations(work, elf, metadata, ir, recomp, converter, clang, cxx, exe):
    """Exercise authenticated active-generation recovery on Linux and Windows."""
    sys.path.insert(0, str(root / "tools_r5900"))
    import run_game
    import shared_ee_ir as shared_ir
    import prepare_c23_cache as cache

    shared_ir.normalize_metadata(metadata, elf)
    meta = shared_ir.read_json(metadata)
    hashes = run_game.hash_ir_modules(ir, meta["functions"], require_owned_directory=True)
    sources = run_game.ir_generation_inputs(elf, run_game.SOURCE_DIR, recomp)
    shared_ir.publish(metadata, sources, hashes)
    original_metadata = metadata.read_bytes()
    module = ir / meta["functions"][0]["ir_path"]
    original_module = module.read_bytes()
    native_marker = work / "translation-cache.json"
    native_marker.write_text("native sentinel", encoding="utf-8")
    native_library = work / f"llvm-chunked" / lib_name
    native_library_digest = digest(native_library)
    cache_dir = cache.cache_directory(work)
    command = [sys.executable, root / "tools_r5900" / "prepare_c23_cache.py", elf,
               "--work-dir", work, "--ee-recomp", recomp, "--llvm-to-c", converter,
               "--clang", clang, "--cxx", cxx, "--emit-jobs", "2"]
    try:
        run(*command)
        first = cache.active_generation(cache_dir)
        assert first is not None
        pointer = cache_dir / "active.json"
        saved = digest(pointer)
        run(*command, "--check-active")
        run(*command)
        assert digest(pointer) == saved
        assert metadata.read_bytes() == original_metadata
        assert native_marker.read_text(encoding="utf-8") == "native sentinel"
        assert digest(native_library) == native_library_digest
        first_library = first / "link" / cache.library_name()
        assert len(subprocess.check_output([str(exe), str(first_library)]).splitlines()) == 64

        # Preserve two complete generations and switch the active pointer
        # before exercising recovery of the earlier authenticated generation.
        import shutil
        second = cache_dir / "generation-recovery_copy"
        shutil.copytree(first, second)
        cache.activate(cache_dir, second)
        assert cache.active_generation(cache_dir) == second
        run(*command, "--recover-generation", first.name)
        assert cache.active_generation(cache_dir) == first
        assert len(subprocess.check_output([str(exe), str(first_library)]).splitlines()) == 64

        # DLL corruption must not disturb the active pointer; the next normal
        # preparation repairs it in a fresh generation using unchanged objects.
        first_library.write_bytes(b"broken DLL")
        recovered_pointer = digest(pointer)
        assert "mismatch" in refuse(*command, "--check-active")
        assert digest(pointer) == recovered_pointer
        run(*command)
        repaired = cache.active_generation(cache_dir)
        assert repaired is not None and repaired != first
        repaired_objects = shared_ir.read_json(repaired / "objects" / "objects-c23.json")
        assert repaired_objects["reused_objects"] == len(meta["functions"])
        repaired_pointer = digest(pointer)
        assert "mismatch" in refuse(*command, "--recover-generation", first.name)
        assert digest(pointer) == repaired_pointer

        # A failed source reauthentication cannot move the published pointer.
        module.write_bytes(original_module + b"\n; stale source\n")
        assert "changed" in refuse(*command)
        assert digest(pointer) == repaired_pointer
        module.write_bytes(original_module)
        assert native_marker.read_text(encoding="utf-8") == "native sentinel"
        assert digest(native_library) == native_library_digest
        print(f"EE C23 {sys.platform} cache: active reuse, recovery, DLL repair, "
              "stale IR refusal and native isolation PASS")
    finally:
        import shutil
        shutil.rmtree(cache_dir, ignore_errors=True)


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
    exe = work / ("dispatch.exe" if windows else "dispatch")
    run(cxx, "-std=c++23", "-O2", "-I", include, "-I", include / "ee",
        "-I", root / "r5900" / "src" / "runtime", driver, *link_flags, "-o", exe)
    for dispatch in ("chunked", "data"):
        outputs = []
        for backend, objects in (("llvm", native), ("c23", c23)):
            library = work / f"{backend}-{dispatch}" / lib_name
            args = [sys.executable, linker, metadata, objects, library,
                    f"--backend={backend}", f"--cxx={cxx}"]
            if dispatch == "data":
                args.append("--data-dispatch")
            run(*args)
            linked = json.loads(library.with_suffix(library.suffix + ".link.json").read_text())
            assert linked["complete"] and linked["backend"] == backend
            assert linked["library_sha256"] == digest(library)
            assert linked["function_count"] == len(functions)
            if windows:
                data = library.read_bytes()
                assert data[:2] == b"MZ"
                pe = struct.unpack_from("<I", data, 0x3c)[0]
                assert data[pe:pe+4] == b"PE\0\0"
                machine, = struct.unpack_from("<H", data, pe + 4)
                characteristics, = struct.unpack_from("<H", data, pe + 22)
                assert machine == 0x8664 and characteristics & 0x2000
            if backend == "c23":
                assert linked["object_manifest_sha256"] == digest(receipt)
                before = digest(library)
                assert "refuses" in refuse(sys.executable, linker, metadata, native, library)
                assert digest(library) == before
            outputs.append(subprocess.check_output([str(exe), str(library)], timeout=60))
        assert outputs[0] == outputs[1], dispatch
        assert len(outputs[0].splitlines()) == 64
    failed = work / "failed" / lib_name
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
    if link_only:
        test_cache_generations(work, elf, metadata, ir, recomp, converter, clang, cxx, exe)
        sys.exit(0)

    # The real game runner must load the same C23 library ABI as native LLVM.
    # Cold C23 orchestration may not create any native LLVM guest artifacts.
    cold = work / "cold-ee"
    native_report, c23_report = work / "native-run.json", work / "c23-run.json"
    runner = recomp.with_name("ee_game_runner.exe" if windows else "ee_game_runner")
    native_command = [runner, elf, work / "llvm-chunked" / lib_name,
                      "--max-dispatches=16", "--entry=0x00100008", "--ee-clock=off",
                      "--kseg-ram", "--memcard-discard-writes", f"--report={native_report}"]
    baseline = subprocess.run([str(arg) for arg in native_command], capture_output=True,
                              text=True, timeout=60)
    launch = [sys.executable, root / "tools_r5900" / "run_game.py", elf,
              "--build-dir", recomp.parent, "--work-dir", cold, "--functions=all",
              "--emit-opt=2", "--emit-jobs=2", "--llvm-to-c", converter, "--clang", clang,
              "--max-dispatches=16", "--ee-clock=off", "--kseg-ram",
              "--memcard-discard-writes", "--report", c23_report]
    actual = subprocess.run([str(arg) for arg in launch], capture_output=True, text=True,
                            timeout=240)
    assert "EE backend=c23" in actual.stdout, actual.stdout + actual.stderr
    assert actual.returncode == baseline.returncode, actual.stdout + actual.stderr
    assert native_report.is_file() and c23_report.is_file(), actual.stdout + actual.stderr
    expected_state = json.loads(native_report.read_text())
    c_state = json.loads(c23_report.read_text())
    for field in ("final_pc", "dispatches", "exit_reason", "dispatch_status",
                  "guest_instruction_attempts", "gpr_lo"):
        assert c_state[field] == expected_state[field], field
    assert c_state["dispatches"] >= 2
    assert not (cold / "objects").exists()
    assert not (cold / "translation-cache.json").exists()
    translated_library = "game-translated.dll" if windows else "libgame-translated.so"
    assert not (cold / translated_library).exists()
    active = cold.with_name(cold.name + "-c23") / "active.json"
    saved_pointer = digest(active)
    saved_metadata = digest(cold / "ir" / "ee_functions.json")
    reused = subprocess.run([str(arg) for arg in launch] + ["--no-recompile"],
                            capture_output=True, text=True, timeout=240)
    assert reused.returncode == actual.returncode, reused.stdout + reused.stderr
    assert digest(active) == saved_pointer
    assert digest(cold / "ir" / "ee_functions.json") == saved_metadata
    assert "no replay expansion" in refuse(*launch, "--auto-expand=1", "--replay-after-expand")
    assert digest(active) == saved_pointer
    print("EE C23 production runner: cold source, native parity and warm reuse PASS")

    # Real live miss: entry-only caller, then JAL to the undiscovered callee.
    import os
    from test_game_runner import make_call_elf
    miss_elf = work / "live-miss.elf"
    make_call_elf(miss_elf)
    live_work = work / "live-ee"
    native_work = work / "live-native"
    live_report = work / "live-c23.json"
    native_live_report = work / "live-native.json"
    base = [sys.executable, root / "tools_r5900" / "run_game.py", miss_elf,
            "--build-dir", recomp.parent, "--emit-opt=2", "--emit-jobs=2",
            "--max-dispatches=8", "--auto-expand=1", "--auto-expand-table=0",
            "--trace-entry=0x00100008", "--ee-clock=off", "--live-full-relink"]
    env = dict(os.environ, PS2_EE_DIRECT_DISPATCH="1")
    def execute(command):
        result = subprocess.run([str(arg) for arg in command], capture_output=True,
                                text=True, timeout=240, env=env)
        assert "EE hot-expand: resumed guest pc=0x00100030" in result.stdout, (
            result.stdout + result.stderr)
        assert result.stdout.count("EE ELF entry") == 1
        assert result.stdout.count("EE trace-entry:") == 1
        assert "with replacement=" in result.stdout
        return result
    native_live = execute(base + ["--work-dir", native_work, "--report", native_live_report])
    live = execute(base + ["--work-dir", live_work, "--report", live_report,
                           "--llvm-to-c", converter, "--clang", clang])
    assert live.returncode == native_live.returncode
    assert "C23 live cache-miss: 1 new guest module(s)" in live.stdout
    actual_state = json.loads(live_report.read_text())
    native_state = json.loads(native_live_report.read_text())
    for field in ("final_pc", "dispatches", "exit_reason", "dispatch_status",
                  "guest_instruction_attempts", "gpr_lo"):
        assert actual_state[field] == native_state[field], field
    assert actual_state["dispatches"] == 3
    cache_root = live_work.with_name(live_work.name + "-c23")
    generation = cache_root / json.loads((cache_root / "active.json").read_text())["generation"]
    live_objects = json.loads((generation / "objects" / "objects-c23.json").read_text())
    assert live_objects["object_count"] == 2 and live_objects["reused_objects"] == 1
    assert len(list(cache_root.glob("generation-*"))) == 2
    assert not (live_work / "objects").exists()
    assert not (live_work / "translation-cache.json").exists()
    assert not (live_work / translated_library).exists()
    print("EE C23 live expansion: one process, 1 reused object, 1 new object, native parity PASS")

    # Canonical relative metadata, authenticated shared IR and ELF-specific
    # C23 generations use the same production linker, not a copied IR tree.
    test_cache_generations(work, elf, metadata, ir, recomp, converter, clang, cxx, exe)
