"""Prove live EE cache misses publish complete C23 generations without replay."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

build, converter, clang = sys.argv[1:]
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tests_r5900" / "tools"))
sys.path.insert(0, str(root / "tools_r5900"))
from test_game_runner import make_call_elf
from replay_ee_dedup_experiment import sha, trace_comparison
from replay_ee_graphics_sweep import architectural_report, report_differences
from prepare_c23_cache import active_generation, cache_directory

def read(path):
    return json.loads(path.read_text(encoding="utf-8"))

def run(command, env, log):
    result = subprocess.run([str(arg) for arg in command], env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    log.write_bytes(result.stdout)
    return result.returncode, result.stdout.decode("utf-8", errors="replace")

with tempfile.TemporaryDirectory(prefix="c23-live-expansion-") as temporary:
    folder = Path(temporary)
    elf = folder / "caller-callee.elf"
    make_call_elf(elf)
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_RTC_FIXED_UTC="1167609600", PS2_HOST_AUDIO="0",
               PS2_VU1_ASYNC="0", PS2_GS_ASYNC="0", PS2_EE_DIRECT_DISPATCH="1",
               PS2_STATE_TRACE_FIRST="1", PS2_STATE_TRACE_LAST="8",
               PS2_STATE_TRACE_EVERY="1", PS2_DISPATCH_TRACE_EVERY="1",
               PS2_RUNTIME_PROFILE="0", PS2_REPORT_SNAPSHOT_MS="0",
               PS2_REPORT_HOTSPOTS="0", PS2_REPORT_BOUNDARY_TIMING="0")
    results = {}
    for backend in ("native", "c23"):
        work = folder / backend
        base = [sys.executable, root / "tools_r5900/run_game.py", elf,
                "--build-dir", build, "--work-dir", work,
                "--functions=entry", "--emit-opt=2", "--emit-jobs=1",
                "--max-dispatches=8", "--timeout-seconds=60",
                "--trace", "--trace-entry=0x00100008"]
        if backend == "c23":
            base += ["--llvm-to-c", converter, "--clang", clang]
        code, text = run(base + ["--link-only"], env, folder / f"{backend}-build.log")
        assert code == 0, text
        metadata = work / "ir/ee_functions.json"
        assert read(metadata)["function_count"] == 1
        old_ir = {p.name: sha(p) for p in (work / "ir").glob("*.ll")}
        if backend == "c23":
            old = active_generation(cache_directory(work))
            assert old is not None
            old_hashes = {p.relative_to(old).as_posix(): sha(p)
                          for p in old.rglob("*") if p.is_file()}
        log = folder / f"{backend}.log"
        report = folder / f"{backend}.json"
        code, text = run(base + ["--no-recompile", "--auto-expand=1", "--auto-expand-table=0",
                                "--live-full-relink", "--report", report], env, log)
        assert report.is_file(), text
        assert "auto-expand: compiling reachable PC 0x00100030" in text, text
        assert "EE hot-expand: resumed guest pc=0x00100030" in text, text
        assert text.count("EE ELF entry") == 1, text
        assert text.count("EE trace-entry:") == 1, text
        assert read(metadata)["function_count"] == 2
        new_ir = {p.name: sha(p) for p in (work / "ir").glob("*.ll")}
        assert len(new_ir) == 2 and all(new_ir.get(k) == v for k, v in old_ir.items())
        if backend == "c23":
            assert "run_game: EE backend=c23, library=" in text, text
            assert "C23 live cache-miss: 1 new guest module(s)" in text, text
            assert not (work / "objects").exists()
            assert not (work / "translation-cache.json").exists()
            current = active_generation(cache_directory(work))
            assert current != old and current is not None
            assert old_hashes == {p.relative_to(old).as_posix(): sha(p)
                                  for p in old.rglob("*") if p.is_file()}
            objects = read(current / "objects/objects-c23.json")
            assert objects["complete"] and objects["object_count"] == 2
            assert objects["reused_objects"] == 1
            assert read(current / "generation.json")["identity"]["ir_hashes"] == new_ir
        results[backend] = (code, architectural_report(report), log, new_ir)
    native, c23 = results["native"], results["c23"]
    assert native[0] == c23[0] and native[0] not in (1, 2), results
    assert native[1]["dispatches"] == c23[1]["dispatches"] == 3, results
    assert native[3] == c23[3], results
    differences = list(report_differences(native[1], c23[1]))
    assert not differences, differences
    trace = trace_comparison(native[2], c23[2])
    assert trace["common_samples"] and not trace["different_common_samples"] and not trace["unpaired_samples"], trace
    checkpoints = [[line for line in arm[2].read_text(errors="replace").splitlines()
                    if line.startswith("EE state: dispatch=")] for arm in (native, c23)]
    assert checkpoints[0] and checkpoints[0] == checkpoints[1], checkpoints
print("Live expansion: exact native/C23 replay, immutable prior generation and one reused object PASS")
