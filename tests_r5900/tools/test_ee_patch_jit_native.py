"""Native VBlank activation of a targeted patched ORC owner vs a patched AOT pair."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from test_ee_patch_vsync import make_elf
from prepare_ee_patch_jit import stage_replacements
from project_ps2_patches import projection_report
from common.ps2_patches import parse_pnach
import run_game
from replay_ee_graphics_sweep import architectural_report, report_differences
from replay_ee_dedup_experiment import trace_comparison

ROOT = Path(__file__).resolve().parents[2]


def verify_patch_jit(build, bridge):
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_IDLE_SKIP="0", PS2_PROFILE_HORIZON="0", PS2_HOST_AUDIO="0",
               PS2_EE_DIRECT_DISPATCH="1", PS2_EE_SUCCESSOR_LINKS="1",
               PS2_STATE_TRACE_FIRST="1", PS2_STATE_TRACE_LAST="2048",
               PS2_STATE_TRACE_EVERY="1", PS2_DISPATCH_TRACE_EVERY="1",
               PS2_RTC_FIXED_UTC="1167609600")
    recomp = run_game.native_executable(build, "ee_recomp", "Release")
    runner = run_game.native_executable(build, "ee_game_runner", "Release")
    with TemporaryDirectory(prefix="ee-native-patch-jit-") as temporary:
        root = Path(temporary).resolve()

        def run(command, expected=0, settings=env):
            result = subprocess.run([str(x) for x in command], env=settings,
                                    capture_output=True, text=True, timeout=90)
            assert result.returncode == expected, (command, result.returncode,
                                                    result.stdout, result.stderr)
            return result

        original = root / "original.elf"
        make_elf(original, 1)
        receipt, projected = projection_report(
            original.read_bytes(),
            parse_pnach(b"[test]\npatch=1,EE,20100040,extended,26100002\n"),
            ["test"], normalize=True, project=True)
        projected_elf = root / "patched.elf"
        projected_elf.write_bytes(projected)
        libraries = {}
        for arm, elf in (("original", original), ("patched", projected_elf)):
            ir, objects = root / (arm + "-ir"), root / (arm + "-objects")
            library = root / (arm + (".dll" if sys.platform == "win32" else ".so"))
            run([recomp, elf, ir])
            run([sys.executable, ROOT / "tools_r5900/verify_ir.py", ir / "*.ll",
                 f"--emit-dir={objects}", "--emit-opt=0", "--jobs=1"])
            run([sys.executable, ROOT / "tools_r5900/link_native_objects.py",
                 ir / "ee_functions.json", objects, library,
                 "--source-root", ROOT / "r5900", "--data-dispatch"])
            libraries[arm] = library
        stage = root / "stage"
        records = stage_replacements(stage, projected, receipt,
            json.loads((root / "original-ir/ee_functions.json").read_text(encoding="utf-8")),
            recomp, run)
        assert len(records) == 1 and records[0]["entry"] == 0x100040, records
        plan = stage / "vsync.txt"
        base = [runner, original, libraries["original"], "--hle-startup", "--kseg-ram",
                "--sif-poll-limit=2048", "--loop-budget=1000000", "--loop-yield-resumes=16",
                "--memcard-discard-writes", "--trace"]
        control = [f"--patch-vsync-plan={plan}", f"--patch-vsync-library={libraries['patched']}"]
        jit = [f"--patch-vsync-plan={plan}", f"--patch-vsync-jit={stage}"]
        jit_env = dict(env, PS2_EE_JIT_LIBRARY=str(bridge))

        def replay(name, options, settings, budget, expected_gpr):
            # Startup writes per-owner acknowledgements. Each process has
            # independent staging acknowledgements, never a persistent journal.
            for ack in stage.glob("owner-*/accepted.txt"):
                ack.unlink()
            report = root / (name + ".json")
            result = run(base + options + [f"--max-dispatches={budget}", f"--report={report}"],
                         3, settings)
            state = architectural_report(report)
            assert state["gpr_lo"][16] == expected_gpr, (name, state)
            log = root / (name + ".log")
            log.write_text(result.stdout, encoding="utf-8")
            return result, state, log

        for budget, expected in ((128, 1), (2048, 3)):
            a, a_state, a_log = replay(f"aot-{budget}", control, env, budget, expected)
            b, b_state, b_log = replay(f"jit-{budget}", jit, jit_env, budget, expected)
            differences = list(report_differences(a_state, b_state))
            assert not differences, differences
            trace = trace_comparison(a_log, b_log)
            assert trace["common_samples"] and not trace["different_common_samples"] and not trace["unpaired_samples"], trace
            checkpoints = lambda result: [line for line in result.stdout.splitlines()
                                          if line.startswith("EE state: dispatch=")]
            assert checkpoints(a) and checkpoints(a) == checkpoints(b)
            assert b.stdout.count("EE patch VSync: activated") == (1 if budget == 2048 else 0)
            assert "EE patch JIT: 1 replacement owners prepared" in b.stdout

        # Missing owner or mismatched projected code must refuse startup,
        # rather than activating a partial replacement set.
        inventory = stage / "inventory.txt"
        raw_inventory = inventory.read_bytes()
        inventory.write_bytes(b"EE_PATCH_JIT_V1\n0\n")
        rejected = run(base + jit, 2, jit_env)
        assert "EE patch JIT inventory rejected" in rejected.stderr
        inventory.write_bytes(raw_inventory)
        owner_plan = stage / "owner-00100040/plan.txt"
        raw_plan = owner_plan.read_bytes()
        lines = raw_plan.decode("ascii").splitlines()
        lines[3] = f"{0x100040} {0x26100001}"
        owner_plan.write_bytes(("\n".join(lines) + "\n").encode("ascii"))
        rejected = run(base + jit, 2, jit_env)
        assert "EE patch JIT owner 00100040 refused" in rejected.stderr
        owner_plan.write_bytes(raw_plan)
        # Fresh unpatched process retains the original native behavior.
        _, state, _ = replay("unpatched-restart", [], env, 2048, 2)
        assert state["gs_fields_started"] == 2
        assert not list(stage.glob("owner-*/accepted.txt"))
    print("PASS: native targeted patch JIT / AOT VBlank parity, preactivation and refusal gates")
