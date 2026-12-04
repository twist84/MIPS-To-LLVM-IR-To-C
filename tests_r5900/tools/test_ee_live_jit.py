"""Qualify native AOT vs live native ORC vs next-launch AOT promotion."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests_r5900" / "tools"))
sys.path.insert(0, str(root / "tools_r5900"))
from test_game_runner import make_call_elf
from replay_ee_dedup_experiment import trace_comparison
from replay_ee_graphics_sweep import architectural_report, report_differences


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def hashes(work):
    return {p.relative_to(work).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in work.rglob("*") if p.is_file() and
            (p.relative_to(work).parts[0] in ("ir", "objects") or
             p.name in ("game-translated.dll", "libgame-translated.so", "translation-cache.json"))}


def run(command, env, log):
    result = subprocess.run([str(arg) for arg in command], env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    log.write_bytes(result.stdout)
    text = result.stdout.decode("utf-8", errors="replace")
    if result.returncode in (1, 2):
        raise AssertionError(text)
    return result.returncode, text


def run_case(build, bridge, idle_skip):
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_RTC_FIXED_UTC="1167609600", PS2_HOST_AUDIO="0",
               PS2_VU1_ASYNC="0", PS2_GS_ASYNC="0", PS2_EE_DIRECT_DISPATCH="1",
               PS2_IDLE_SKIP=idle_skip, PS2_STATE_TRACE_FIRST="1", PS2_STATE_TRACE_LAST="8",
               PS2_STATE_TRACE_EVERY="1", PS2_DISPATCH_TRACE_EVERY="1",
               PS2_RUNTIME_PROFILE="0", PS2_REPORT_SNAPSHOT_MS="0",
               PS2_REPORT_HOTSPOTS="0", PS2_REPORT_BOUNDARY_TIMING="0")
    with TemporaryDirectory(prefix="ee-hybrid-jit-") as temporary:
        folder = Path(temporary)
        elf = folder / "caller-callee.elf"
        make_call_elf(elf)
        base = [sys.executable, root / "tools_r5900/run_game.py", elf,
                "--build-dir", build, "--functions=entry", "--emit-opt=2", "--emit-jobs=1",
                "--max-dispatches=8", "--timeout-seconds=60", "--trace",
                "--trace-entry=0x00100008"]
        control = base + ["--work-dir", folder / "control"]
        work = folder / "jit"
        candidate = base + ["--work-dir", work]
        metadata = work / "ir/ee_functions.json"
        journal = folder / "discoveries.json"
        control_report, control_log = folder / "control.json", folder / "control.log"
        expected_code, expected_text = run(control + ["--extra-functions=0x00100030",
            "--report", control_report], env, control_log)
        assert control_report.is_file(), expected_text
        # Re-lift a patched callee's delay slot from a distinct projected
        # ELF without touching the full AOT control or the discovery journal.
        from prepare_ee_patch_jit import stage_replacements
        from project_ps2_patches import projection_report
        from common.ps2_patches import parse_pnach
        import run_game
        receipt, projected = projection_report(
            elf.read_bytes(), parse_pnach(b"[test]\npatch=1,EE,20100034,extended,24020007\n"),
            ["test"], normalize=True, project=True)
        control_work = folder / "control"
        control_before = hashes(control_work)
        records = stage_replacements(folder / "patch-stage", projected, receipt,
            read(control_work / "ir/ee_functions.json"),
            run_game.native_executable(build, "ee_recomp", "Release"),
            lambda command: subprocess.run([str(arg) for arg in command],
                check=True, capture_output=True, timeout=60))
        assert [record["entry"] for record in records] == [0x00100030], records
        assert [0x00100034, 0x24020007] in [list(pair) for pair in records[0]["words"]]
        assert hashes(control_work) == control_before
        code, text = run(candidate + ["--link-only"], env, folder / "build.log")
        assert code == 0 and read(metadata)["function_count"] == 1, text
        before = hashes(work)
        assert before
        live_report, live_log = folder / "live.json", folder / "live.log"
        progress = folder / "jit-progress.json"
        code, text = run(candidate + ["--no-recompile", "--auto-expand=1", "--auto-expand-table=0",
            "--jit-discovery-journal", journal, "--jit-progress-file", progress, "--report", live_report],
            dict(env, PS2_EE_JIT_LIBRARY=str(bridge)), live_log)
        assert code == expected_code and live_report.is_file(), text
        assert "EE JIT: resumed guest pc=0x00100030 (no replay)" in text, text
        assert "EE JIT: persisted admitted entry 0x00100030" in text, text
        assert text.count("EE ELF entry") == 1 and text.count("EE trace-entry:") == 1, text
        assert read(metadata)["function_count"] == 1 and hashes(work) == before, text
        assert read(progress) == {"aot": 1, "jit": 1}
        assert [row["entry"] for row in read(journal)["entries"]] == [0x00100030]
        original_journal = journal.read_bytes()
        promote_report, promote_log = folder / "promoted.json", folder / "promoted.log"
        code, text = run(candidate + ["--no-recompile", "--jit-discovery-journal", journal,
            "--report", promote_report], env, promote_log)
        assert code == expected_code and promote_report.is_file(), text
        assert "EE JIT: discovery promotion complete before native launch" in text, text
        assert "EE JIT: resumed" not in text, text
        assert read(metadata)["function_count"] == 2 and journal.read_bytes() == original_journal
        assert all(hashes(work).get(name) == value for name, value in before.items()
                   if name.endswith(".ll") or name.endswith(".o"))
        control_state = architectural_report(control_report)
        assert control_state["dispatches"] == 3, control_state
        for report, log in ((live_report, live_log), (promote_report, promote_log)):
            differences = list(report_differences(architectural_report(report), control_state))
            assert not differences, differences
            trace = trace_comparison(control_log, log)
            assert trace["common_samples"] and not trace["different_common_samples"] and not trace["unpaired_samples"], trace
            checkpoints = [[line for line in path.read_text(errors="replace").splitlines()
                            if line.startswith("EE state: dispatch=")] for path in (control_log, log)]
            assert checkpoints[0] and checkpoints[0] == checkpoints[1], checkpoints
    print(f"PASS: exact native AOT / live ORC / next-launch promotion; unchanged first-session AOT cache; idle_skip={idle_skip}")


def main():
    build, bridge = map(lambda x: Path(x).resolve(), sys.argv[1:])
    assert bridge.is_file(), bridge
    for idle_skip in ("0", "1"):
        run_case(build, bridge, idle_skip)
    from test_ee_patch_jit_native import verify_patch_jit
    verify_patch_jit(build, bridge)


if __name__ == "__main__":
    main()
