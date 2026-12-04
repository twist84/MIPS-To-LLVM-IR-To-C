"""Native VBlank activation of a targeted patched ORC owner vs a patched AOT pair."""
import json
import hashlib
import os
from pathlib import Path
import subprocess
import struct
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch

from test_ee_patch_vsync import make_elf
from prepare_ee_patch_jit import main as patch_main, stage_replacements
from r5900_layout import game_identity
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

        # Same scalar owner, but timing zero must select the replacement
        # before the first VBlank (and retain it across later VBlanks).
        boot_plan = root / "boot.txt"
        boot_plan.write_text(
            "ps2-executable-vsync-v3\n1\n00100040 26100001 26100002 ffffffff 0\n",
            encoding="ascii", newline="\n")
        boot = [f"--patch-vsync-plan={boot_plan}", f"--patch-vsync-jit={stage}"]
        for budget, expected in ((128, 2), (2048, 4)):
            result, state, _ = replay(f"boot-{budget}", boot, jit_env, budget, expected)
            assert result.stdout.count("EE boot patch: activated before guest execution, dispatch=0") == 1
            if budget == 128:
                assert state["gs_fields_started"] == 0
        for options in ([f"--patch-vsync-plan={boot_plan}",
                         f"--patch-vsync-library={libraries['patched']}"],
                        boot + ["--patch-jit-toggle-field=2"]):
            rejected = run(base + options, 2, jit_env)
            assert "EE boot patches require sparse fixed executable owners" in rejected.stderr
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
        # Exercise the opt-in startup supervisor with a genuine original
        # translation receipt and CRC-matched extracted-disc fixture. Redirect
        # only the canonical cache location, never the authentication code.
        game, original_identity = game_identity(original)
        generated = root / "generated"
        work = generated / game / "ee"
        run([sys.executable, ROOT / "tools_r5900/run_game.py", original,
             "--build-dir", build, "--work-dir", work, "--functions=all",
             "--emit-opt=0", "--emit-jobs=1", "--link-only"])
        (root / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\\\original.elf;1\n",
                                         encoding="ascii")
        patches = root / "patches"
        patches.mkdir()
        (patches / (original_identity["crc"] + ".pnach")).write_bytes(
            b"[test]\npatch=1,EE,20100040,extended,26100002\n")
        journal = root / "jit-discovery.json"
        journal.write_bytes(b"unmodified sentinel")

        def cache_hashes():
            return {path.relative_to(work).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                    for path in work.rglob("*") if path.is_file()}

        before = cache_hashes()
        assert before
        startup_report = root / "startup.json"
        actual_run = subprocess.run
        launches = []

        def observe(command, **kwargs):
            if Path(command[0]).resolve() == runner.resolve():
                launches.append(command)
                result = actual_run(command + [f"--report={startup_report}"],
                                    **kwargs, capture_output=True, text=True, timeout=90)
                assert "EE patch JIT: 1 replacement owners prepared" in result.stdout, result
                assert result.stdout.count("EE patch VSync: activated") == 1, result
                return result
            return actual_run(command, **kwargs)

        argv = ["prepare_ee_patch_jit", str(original), "--patch-dir", str(patches),
                "--group", "test", "--build-dir", str(build), "--execute",
                "--bridge", str(bridge), "--disc-folder", str(root),
                "--max-dispatches", "2048"]
        with (patch.object(sys, "argv", argv), patch.dict(os.environ, env, clear=True),
              patch("prepare_ee_patch_jit.canonical_ee", return_value=work),
              patch("audit_ps2_patch_gameplay.GENERATED_DIR", generated),
              patch("subprocess.run", side_effect=observe)):
            assert patch_main() == 3
        assert len(launches) == 1 and startup_report.is_file()
        startup_state = architectural_report(startup_report)
        assert startup_state["gpr_lo"][16] == 3 and startup_state["gs_fields_started"] == 2
        assert cache_hashes() == before and journal.read_bytes() == b"unmodified sentinel"
        assert not Path(next(arg.split("=", 1)[1] for arg in launches[0]
                             if arg.startswith("--patch-vsync-jit="))).exists()
    print("PASS: native targeted patch JIT / AOT VBlank parity, preactivation and refusal gates")
    print("PASS: authenticated original AOT startup, isolated patch stage and read-only cache")
    verify_injected_patch_jit(build, bridge)
    verify_paired_jump_table_jit(build, bridge)
    verify_patch_jit_idle(build, bridge)
    verify_combined_patch_jit_data(build, bridge)
    verify_combined_patch_jit_data(build, bridge, toggle=True)
    verify_patch_jit_discovery(build, bridge)
    verify_patch_jit_toggle(build, bridge)


def verify_injected_patch_jit(build, bridge):
    """Exercise a J trampoline and a JAL tail wrapper in one native session."""
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_IDLE_SKIP="0", PS2_PROFILE_HORIZON="0", PS2_HOST_AUDIO="0",
               PS2_EE_DIRECT_DISPATCH="1", PS2_EE_SUCCESSOR_LINKS="1",
               PS2_STATE_TRACE_FIRST="1", PS2_STATE_TRACE_LAST="2048",
               PS2_STATE_TRACE_EVERY="1", PS2_DISPATCH_TRACE_EVERY="1",
               PS2_RTC_FIXED_UTC="1167609600")
    recomp = run_game.native_executable(build, "ee_recomp", "Release")
    runner = run_game.native_executable(build, "ee_game_runner", "Release")
    with TemporaryDirectory(prefix="ee-native-injected-patch-jit-") as temporary:
        root = Path(temporary).resolve()

        def run(command, expected=0, settings=env):
            result = subprocess.run([str(x) for x in command], env=settings,
                                    capture_output=True, text=True, timeout=90)
            assert result.returncode == expected, (command, result.returncode,
                                                    result.stdout, result.stderr)
            return result

        def jump(address, opcode=2):
            return (opcode << 26) | (address >> 2)

        original = root / "original.elf"
        make_elf(original, 1)
        image = bytearray(original.read_bytes())
        image.extend(bytes(0x1b0 - len(image)))
        struct.pack_into("<I", image, 52 + 16, 0xb0)
        # The first call precedes activation; the second and third follow it.
        # The third re-enters the sprite routine; the second invokes a
        # separately owned, unchanged callee through the injected wrapper.
        fixture = {36: jump(0x100060, 3), 44: jump(0x100040, 3), 48: 0,
                   52: 0x02001021, 56: 8, 60: 0x8d2300a0,
                   64: 0x26100001, 68: 0, 72: 0x03e00008, 76: 0,
                   96: 0x26100001, 100: 0x03e00008, 104: 0}
        for offset, word in fixture.items():
            struct.pack_into("<I", image, 0x100 + offset, word)
        original.write_bytes(image)
        changes = {0x100040: jump(0x100080), 0x100080: 0x26100001,
                   0x100084: 0x26100001, 0x100088: jump(0x100048), 0x10008c: 0,
                   0x100024: jump(0x100090, 3), 0x100090: 0x26100002,
                   0x100094: jump(0x100060), 0x100098: 0}
        raw = ("[injected]\n" + "".join(f"patch=1,EE,{0x20000000 | pc:08X},extended,{word:08X}\n"
                                        for pc, word in changes.items())).encode("ascii")
        receipt, projected = projection_report(image, parse_pnach(raw), ["injected"],
                                               normalize=True, project=True)
        patched_elf = root / "patched.elf"
        patched_elf.write_bytes(projected)
        libraries = {}
        for arm, elf in (("original", original), ("patched", patched_elf)):
            ir, objects = root / (arm + "-ir"), root / (arm + "-objects")
            library = root / (arm + (".dll" if sys.platform == "win32" else ".so"))
            run([recomp, elf, ir])
            run([sys.executable, ROOT / "tools_r5900/verify_ir.py", ir / "*.ll",
                 f"--emit-dir={objects}", "--emit-opt=0", "--jobs=1"])
            run([sys.executable, ROOT / "tools_r5900/link_native_objects.py",
                 ir / "ee_functions.json", objects, library,
                 "--source-root", ROOT / "r5900", "--data-dispatch"])
            libraries[arm] = library
        metadata = json.loads((root / "original-ir/ee_functions.json").read_text(encoding="utf-8"))
        stage = root / "stage"
        records = stage_replacements(stage, projected, receipt, metadata, recomp, run,
                                     allow_injected=True)
        selected = {record["entry"]: record for record in records}
        assert set(selected) == {0x100008, 0x100040, 0x100090}, records
        assert selected[0x100040]["new_blocks"] == [0x100048, 0x100080], records
        assert selected[0x100090]["original_owner"] == 0, records
        assert selected[0x100090]["blocks"] == [0x100090], records
        assert (stage / "inventory.txt").read_text(encoding="ascii").startswith("EE_PATCH_JIT_V2\n")
        plan = stage / "vsync.txt"
        base = [runner, original, libraries["original"], "--hle-startup", "--kseg-ram",
                "--sif-poll-limit=2048", "--loop-budget=1000000", "--loop-yield-resumes=16",
                "--memcard-discard-writes", "--trace"]
        control = [f"--patch-vsync-plan={plan}", f"--patch-vsync-library={libraries['patched']}"]
        jit = [f"--patch-vsync-plan={plan}", f"--patch-vsync-jit={stage}"]
        jit_env = dict(env, PS2_EE_JIT_LIBRARY=str(bridge))

        def replay(name, options, settings, budget, expected):
            for ack in stage.glob("owner-*/accepted.txt"):
                ack.unlink()
            report = root / (name + ".json")
            result = run(base + options + [f"--max-dispatches={budget}", f"--report={report}"],
                         3, settings)
            state = architectural_report(report)
            assert state["gpr_lo"][16] == expected, (name, state, result.stdout)
            log = root / (name + ".log")
            log.write_text(result.stdout, encoding="utf-8")
            return result, state, log

        for budget, expected in ((128, 1), (2048, 6)):
            a, a_state, a_log = replay(f"aot-{budget}", control, env, budget, expected)
            b, b_state, b_log = replay(f"jit-{budget}", jit, jit_env, budget, expected)
            differences = list(report_differences(a_state, b_state))
            assert not differences, differences
            trace = trace_comparison(a_log, b_log)
            assert trace["common_samples"] and not trace["different_common_samples"] and not trace["unpaired_samples"], trace
            assert b.stdout.count("EE patch VSync: activated") == (1 if budget == 2048 else 0)
        _, original_state, _ = replay("unpatched-restart", [], env, 2048, 3)
        assert original_state["gs_fields_started"] == 2

        # A declared new block must not collide with original dispatch.
        inventory = stage / "inventory.txt"
        original_inventory = inventory.read_text(encoding="ascii")
        inventory.write_text(original_inventory.replace(
            f"{0x100090} 0 1 {0x100090}", f"{0x100090} 0 1 {0x100060}"),
            encoding="ascii", newline="\n")
        rejected = run(base + jit, 2, jit_env)
        assert "EE patch JIT new dispatch inventory rejected" in rejected.stderr
    print("PASS: native injected J trampoline / JAL tail wrapper VBlank parity, original callee and refusal gates")


def verify_paired_jump_table_jit(build, bridge):
    """Original and patched missing switch cases must work on both sides of VBlank."""
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_IDLE_SKIP="0", PS2_PROFILE_HORIZON="0", PS2_HOST_AUDIO="0",
               PS2_EE_DIRECT_DISPATCH="1", PS2_EE_SUCCESSOR_LINKS="1",
               PS2_STATE_TRACE_FIRST="1", PS2_STATE_TRACE_LAST="2048",
               PS2_STATE_TRACE_EVERY="1", PS2_DISPATCH_TRACE_EVERY="1",
               PS2_RTC_FIXED_UTC="1167609600")
    recomp = run_game.native_executable(build, "ee_recomp", "Release")
    runner = run_game.native_executable(build, "ee_game_runner", "Release")
    with TemporaryDirectory(prefix="ee-native-paired-switch-") as temporary:
        root = Path(temporary).resolve()

        def run(command, expected=0, settings=env):
            result = subprocess.run([str(x) for x in command], env=settings,
                                    capture_output=True, text=True, timeout=120)
            assert result.returncode == expected, (command, result.returncode,
                                                    result.stdout, result.stderr)
            return result

        original = root / "original.elf"
        make_elf(original, 1)
        image = bytearray(original.read_bytes())
        image.extend(bytes(0x1d0 - len(image)))
        struct.pack_into("<I", image, 52 + 16, 0xd0)
        jal = 0x0c040010
        fixture = {
            8: jal, 12: 0x24020000, 36: jal, 40: 0x24020000,
            44: jal, 48: 0x24020001, 52: 0x02001021, 56: 8, 60: 0,
            64: 0x2c410002, 68: 0x10200008, 72: 0,
            76: 0x3c030010, 80: 0x00021080, 84: 0x246300c0,
            88: 0x00431021, 92: 0x8c420000, 96: 0x00400008, 100: 0,
            104: 0x26100008, 108: 0x03e00008, 112: 0,
            128: 0x26100001, 132: 0x03e00008, 136: 0,
            144: 0x26100004, 148: 0x03e00008, 152: 0,
            192: 0x00100080, 196: 0x00100090,
        }
        for offset, word in fixture.items():
            struct.pack_into("<I", image, 0x100 + offset, word)
        original.write_bytes(image)
        receipt, projected = projection_report(
            bytes(image), parse_pnach(b"[switch]\npatch=1,EE,20100080,extended,26100002\n"),
            ["switch"], normalize=True, project=True)
        patched_elf = root / "patched.elf"
        patched_elf.write_bytes(projected)
        libraries = {}
        for arm, elf, full in (("base", original, False), ("original", original, True),
                               ("patched", patched_elf, True)):
            ir, objects = root / (arm + "-ir"), root / (arm + "-objects")
            library = root / (arm + (".dll" if sys.platform == "win32" else ".so"))
            options = ["--functions=0x100008,0x100040,0x100080,0x100090"] if full else []
            run([recomp, elf, ir, *options])
            run([sys.executable, ROOT / "tools_r5900/verify_ir.py", ir / "*.ll",
                 f"--emit-dir={objects}", "--emit-opt=0", "--jobs=1"])
            run([sys.executable, ROOT / "tools_r5900/link_native_objects.py",
                 ir / "ee_functions.json", objects, library,
                 "--source-root", ROOT / "r5900", "--data-dispatch"])
            libraries[arm] = library
        metadata = json.loads((root / "base-ir/ee_functions.json").read_text(encoding="utf-8"))
        stage = root / "stage"
        records = stage_replacements(stage, projected, receipt, metadata, recomp, run,
                                     original=bytes(image), allow_jump_tables=True)
        assert [r["entry"] for r in records] == [0x100080, 0x100090], records
        assert all("original_pair" in r for r in records), records
        assert [r["blocks"] for r in records] == [[0x100080], [0x100090]], records
        assert (stage / "inventory.txt").read_text(encoding="ascii").startswith("EE_PATCH_JIT_V3\n")
        plan = stage / "vsync.txt"
        common = ["--hle-startup", "--kseg-ram", "--sif-poll-limit=2048",
                  "--loop-budget=1000000", "--loop-yield-resumes=16",
                  "--memcard-discard-writes", "--trace", f"--patch-vsync-plan={plan}"]
        control = [runner, original, libraries["original"], *common,
                   f"--patch-vsync-library={libraries['patched']}"]
        jit = [runner, original, libraries["base"], *common, f"--patch-vsync-jit={stage}"]
        jit_env = dict(env, PS2_EE_JIT_LIBRARY=str(bridge))

        def replay(name, command, settings, budget, expected):
            for ack in stage.glob("*/accepted.txt"):
                ack.unlink()
            report = root / (name + ".json")
            result = run(command + [f"--max-dispatches={budget}", f"--report={report}"],
                         3, settings)
            state = architectural_report(report)
            assert state["gpr_lo"][16] == expected, (name, state, result.stdout)
            log = root / (name + ".log")
            log.write_text(result.stdout, encoding="utf-8")
            return result, state, log

        for budget, expected in ((128, 1), (2048, 7)):
            a, a_state, a_log = replay(f"aot-{budget}", control, env, budget, expected)
            b, b_state, b_log = replay(f"jit-{budget}", jit, jit_env, budget, expected)
            differences = list(report_differences(a_state, b_state))
            assert not differences, differences
            trace = trace_comparison(a_log, b_log)
            assert trace["common_samples"] and not trace["different_common_samples"] and not trace["unpaired_samples"], trace
            assert b.stdout.count("EE patch VSync: activated") == (1 if budget == 2048 else 0)
        # Both switch roots remain callable after deactivation. Compare
        # against the complete unpatched AOT library, including the unchanged
        # second case, with the same dispatch and field budget.
        from prepare_ee_patch_jit import certify_toggle_fields
        certify_toggle_fields([2], receipt, records)
        unpatched = [runner, original, libraries["original"],
                     *[arg for arg in common if not arg.startswith("--patch-vsync-plan=")]]
        a, a_state, a_log = replay("toggle-original-aot", unpatched, env, 2048, 6)
        b, b_state, b_log = replay("toggle-paired-jit", jit + ["--patch-jit-toggle-field=2"],
                                   jit_env, 2048, 6)
        differences = list(report_differences(a_state, b_state))
        assert not differences, differences
        trace = trace_comparison(a_log, b_log)
        assert trace["common_samples"] and not trace["different_common_samples"] and not trace["unpaired_samples"], trace
        assert "EE patch JIT toggle: field=2 active=0" in b.stdout
        assert "EE patch JIT toggle summary: completed=1 requested=1" in b.stdout
        print("PASS: reversible paired jump-table dispatch after VBlank deactivation")
        # Build both sparse arms from the certified private generation.
        # No guest execution from either new library is permitted yet.
        from ee_patch_aot_overlay import build_sparse_overlay
        from prepare_ee_patch_jit import stage_identity
        stage_files = stage_identity(stage, records)
        stage_inputs = {"fixture": receipt, "base_metadata": metadata}
        overlay_root = root / "overlays"
        original_hashes = {path: hashlib.sha256(path.read_bytes()).hexdigest()
                           for path in (original, libraries["base"],
                                        root / "base-ir/ee_functions.json")}

        def validate_overlay():
            assert stage_identity(stage, records) == stage_files
            assert all(hashlib.sha256(path.read_bytes()).hexdigest() == value
                       for path, value in original_hashes.items())

        cold = build_sparse_overlay(stage, records, overlay_root, stage_inputs,
                                    stage_files, 0, validate_overlay)
        warm = build_sparse_overlay(stage, records, overlay_root, stage_inputs,
                                    stage_files, 0, validate_overlay)
        assert not cold["hit"] and warm["hit"]
        assert cold["path"] == warm["path"] and cold["libraries"] == warm["libraries"]
        assert cold["projected_owners"] == cold["original_paired_owners"] == 2
        generation = Path(cold["path"])
        assert len(list(generation.iterdir())) == 3

        # Reuse the exact admission plan and permanent AOT library, without
        # an ORC bridge. Check both active and inactive paired targets.
        from ee_patch_aot_overlay import copy_private_overlay, library_name
        private = root / "native-overlay"
        copy_private_overlay(warm, private)
        overlay = jit + [f"--patch-aot-overlay={private}"]
        for budget, expected in ((128, 1), (2048, 7)):
            a, a_state, a_log = replay(f"overlay-aot-{budget}", control, env, budget, expected)
            b, b_state, b_log = replay(f"overlay-native-{budget}", overlay, env, budget, expected)
            assert not list(report_differences(a_state, b_state))
            trace = trace_comparison(a_log, b_log)
            assert trace["common_samples"] and not trace["different_common_samples"] and not trace["unpaired_samples"], trace
            assert "EE sparse AOT: 2 projected owners admitted, paired=1" in b.stdout
            assert b.stdout.count("EE patch VSync: activated") == (1 if budget == 2048 else 0)
        a, a_state, a_log = replay("overlay-original-aot", unpatched, env, 2048, 6)
        b, b_state, b_log = replay("overlay-original-native", overlay + ["--patch-jit-toggle-field=2"],
                                   env, 2048, 6)
        assert not list(report_differences(a_state, b_state))
        trace = trace_comparison(a_log, b_log)
        assert trace["common_samples"] and not trace["different_common_samples"] and not trace["unpaired_samples"], trace
        assert "EE patch JIT toggle: field=2 active=0" in b.stdout
        assert "EE patch JIT toggle summary: completed=1 requested=1" in b.stdout
        for ack in stage.glob("*/accepted.txt"):
            ack.unlink()
        original_native = private / library_name("original")
        original_raw = original_native.read_bytes()
        original_native.unlink()
        refused = run(overlay, 2, env)
        assert "EE patch VSync: activated" not in refused.stdout
        assert "cannot load sparse AOT library" in refused.stderr
        original_native.write_bytes(original_raw)
        projected_native = private / library_name("projected")
        projected_native.write_bytes(libraries["base"].read_bytes())
        refused = run(overlay, 2, env)
        assert "EE patch VSync: activated" not in refused.stdout
        assert "sparse AOT entry missing" in refused.stderr
        validate_overlay()
        print("PASS: sparse native AOT runtime admission, original/projected parity and missing owner refusal")

        library = generation / next(iter(cold["libraries"]))
        raw_library = library.read_bytes()
        library.write_bytes(raw_library + b"corrupt")
        try:
            build_sparse_overlay(stage, records, overlay_root, stage_inputs,
                                 stage_files, 0, validate_overlay)
        except ValueError as error:
            assert "library hash differs" in str(error), error
        else:
            raise AssertionError("corrupt sparse overlay accepted")
        assert library.read_bytes() == raw_library + b"corrupt"
        validate_overlay()
        print("PASS: sparse native AOT overlay build, paired partitions, warm reuse and corruption refusal")
        # Tampering with the preactivation arm must refuse before guest entry.
        for ack in stage.glob("*/accepted.txt"):
            ack.unlink()
        original_plan = stage / "original-00100080/plan.txt"
        raw = original_plan.read_text(encoding="ascii")
        original_plan.write_text(raw.replace(f"{0x100080} {0x26100001}",
                                             f"{0x100080} {0x26100002}"),
                                 encoding="ascii", newline="\n")
        rejected = run(jit, 2, jit_env)
        assert "EE patch JIT original owner 00100080 refused" in rejected.stderr, rejected.stderr
    print("PASS: paired original/patched missing jump-table cases, unchanged case and VBlank parity")


def verify_patch_jit_idle(build, bridge):
    """An unchanged permanent AOT RAM-poll loop must accelerate identically."""
    import re
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_IDLE_SKIP="0", PS2_PROFILE_HORIZON="0", PS2_HOST_AUDIO="0",
               PS2_EE_DIRECT_DISPATCH="1", PS2_EE_SUCCESSOR_LINKS="1",
               PS2_RTC_FIXED_UTC="1167609600")
    recomp = run_game.native_executable(build, "ee_recomp", "Release")
    runner = run_game.native_executable(build, "ee_game_runner", "Release")
    with TemporaryDirectory(prefix="ee-native-patch-idle-") as temporary:
        root = Path(temporary).resolve()

        def run(command, expected=0, settings=env):
            result = subprocess.run([str(x) for x in command], env=settings,
                                    capture_output=True, text=True, timeout=120)
            assert result.returncode == expected, (command, result.returncode,
                                                    result.stdout, result.stderr)
            return result

        original = root / "original.elf"
        make_elf(original, 1, poll=True)
        receipt, projected = projection_report(
            original.read_bytes(),
            parse_pnach(b"[test]\npatch=1,EE,20100040,extended,26100002\n"),
            ["test"], normalize=True, project=True)
        ir, objects = root / "ir", root / "objects"
        library = root / ("original.dll" if sys.platform == "win32" else "original.so")
        run([recomp, original, ir])
        run([sys.executable, ROOT / "tools_r5900/verify_ir.py", ir / "*.ll",
             f"--emit-dir={objects}", "--emit-opt=0", "--jobs=1"])
        run([sys.executable, ROOT / "tools_r5900/link_native_objects.py",
             ir / "ee_functions.json", objects, library,
             "--source-root", ROOT / "r5900", "--data-dispatch"])
        metadata = json.loads((ir / "ee_functions.json").read_text(encoding="utf-8"))
        stage = root / "stage"
        stage_replacements(stage, projected, receipt, metadata, recomp, run)
        base = [runner, original, library, "--hle-startup", "--kseg-ram",
                "--sif-poll-limit=2048", "--loop-budget=1000000", "--loop-yield-resumes=16",
                "--memcard-discard-writes", "--trace",
                f"--patch-vsync-plan={stage / 'vsync.txt'}", f"--patch-vsync-jit={stage}",
                "--max-dispatches=512"]
        states, traces = [], []
        for idle in ("0", "1"):
            for ack in stage.glob("*/accepted.txt"):
                ack.unlink()
            report = root / f"idle-{idle}.json"
            settings = dict(env, PS2_EE_JIT_LIBRARY=str(bridge), PS2_IDLE_SKIP=idle)
            result = run(base + [f"--report={report}"], 3, settings)
            states.append(architectural_report(report))
            traces.append([line for line in result.stdout.splitlines() if line.startswith("dispatch=")])
            if idle == "1":
                assert "EE patch JIT: idle skip enabled for unaffected permanent AOT entries only" in result.stdout
                counts = re.search(r"EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)",
                                   result.stderr)
                assert counts and int(counts[1]) > 0 and int(counts[2]) > 0 and int(counts[3]) == 0, result.stderr
        assert states[0]["gpr_lo"][16] == 1, states[0]
        differences = list(report_differences(states[0], states[1]))
        assert not differences, differences
        assert traces[0] and traces[0] == traces[1]
    print("PASS: patch-JIT unaffected permanent AOT polling loop idle acceleration and exact parity")


def verify_combined_patch_jit_data(build, bridge, toggle=False):
    """Both plans commit at VBlank, releasing a RAM poll into patched code."""
    from prepare_ee_patch_jit import combined_data_plan
    import re
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_IDLE_SKIP="0", PS2_PROFILE_HORIZON="0", PS2_HOST_AUDIO="0",
               PS2_EE_DIRECT_DISPATCH="1", PS2_EE_SUCCESSOR_LINKS="1",
               PS2_RTC_FIXED_UTC="1167609600")
    recomp = run_game.native_executable(build, "ee_recomp", "Release")
    runner = run_game.native_executable(build, "ee_game_runner", "Release")
    with TemporaryDirectory(prefix="ee-native-combined-patch-jit-") as temporary:
        root = Path(temporary).resolve()

        def run(command, expected=0, settings=env):
            result = subprocess.run([str(x) for x in command], env=settings,
                                    capture_output=True, text=True, timeout=120)
            assert result.returncode == expected, (command, result.returncode,
                                                    result.stdout, result.stderr)
            return result

        original = root / "original.elf"
        make_elf(original, 1, poll=True)
        if toggle:
            image = bytearray(original.read_bytes())
            image[0x100:] = bytes(0x70)
            struct.pack_into("<I", image, 52 + 16, 0x70)
            # Original callee, RAM poll, legitimate guest store, long loop,
            # patched callee and final RAM observation in v1.
            for offset, word in {
                8: 0x0c040018, 12: 0x3c090010,
                16: 0x8d280080, 20: 0x1100fffe, 24: 0,
                28: 0x3c0a3456, 32: 0x354a789a, 36: 0xad2a0080,
                40: 0x3c080040, 44: 0x2508ffff, 48: 0x1500fffe, 52: 0,
                56: 0x0c040018, 60: 0, 64: 0x02001021,
                68: 8, 72: 0x8d230080,
                96: 0x26100001, 100: 0x03e00008, 104: 0,
            }.items():
                struct.pack_into("<I", image, 0x100 + offset, word)
            original.write_bytes(image)
        data = original.read_bytes()
        code_pc = 0x100060 if toggle else 0x100040
        patch_file = parse_pnach(
            (f"[code]\npatch=1,EE,{0x20000000 | code_pc:08x},extended,26100002\n"
             "[ram]\npatch=1,EE,20100080,extended,12345678\n").encode("ascii"))
        receipt, projected = projection_report(data, patch_file, ["code"], normalize=True, project=True)
        patched_elf = root / "patched.elf"
        patched_elf.write_bytes(projected)
        libraries = {}
        for arm, elf in (("original", original), ("patched", patched_elf)):
            ir, objects = root / (arm + "-ir"), root / (arm + "-objects")
            library = root / (arm + (".dll" if sys.platform == "win32" else ".so"))
            run([recomp, elf, ir])
            run([sys.executable, ROOT / "tools_r5900/verify_ir.py", ir / "*.ll",
                 f"--emit-dir={objects}", "--emit-opt=0", "--jobs=1"])
            run([sys.executable, ROOT / "tools_r5900/link_native_objects.py",
                 ir / "ee_functions.json", objects, library,
                 "--source-root", ROOT / "r5900", "--data-dispatch"])
            libraries[arm] = library
        metadata = json.loads((root / "original-ir/ee_functions.json").read_text(encoding="utf-8"))
        stage = root / "stage"
        records = stage_replacements(stage, projected, receipt, metadata, recomp, run)
        data_path = root / "data-vsync.txt"
        data_path.write_bytes(combined_data_plan(data, patch_file, ["code"], ["ram"], metadata, records))
        base = [runner, original, libraries["original"], "--hle-startup", "--kseg-ram",
                "--sif-poll-limit=2048", "--loop-budget=1000000", "--loop-yield-resumes=16",
                "--memcard-discard-writes", "--trace", "--max-dispatches=4096",
                f"--patch-vsync-plan={stage / 'vsync.txt'}", f"--patch-data-vsync-plan={data_path}"]
        arms = [
            ("aot", [f"--patch-vsync-library={libraries['patched']}"], env),
            ("jit", [f"--patch-vsync-jit={stage}"], dict(env, PS2_EE_JIT_LIBRARY=str(bridge))),
            ("jit-idle", [f"--patch-vsync-jit={stage}"],
             dict(env, PS2_EE_JIT_LIBRARY=str(bridge), PS2_IDLE_SKIP="1"))]
        if toggle:
            assert len(records) == 1 and records[0]["entry"] == code_pc, records
            metadata_path = root / "original-ir/ee_functions.json"
            before = {path: hashlib.sha256(path.read_bytes()).hexdigest()
                      for path in (original, metadata_path, libraries["original"])}
            for fields, expected, active in (([2], 0x3456789a, 0),
                                             ([2, 3], 0x12345678, 1)):
                schedule = [f"--patch-data-toggle-field={field}" for field in fields]
                states, traces = [], []
                for name, options, settings in arms:
                    for ack in stage.glob("*/accepted.txt"):
                        ack.unlink()
                    report = root / f"{name}-{active}.json"
                    result = run(base + options + schedule + [f"--report={report}"], 3, settings)
                    state = architectural_report(report)
                    field_count = state["gs_fields_started"]
                    assert field_count >= 3 and state["final_pc"] == 0, state
                    assert state["gpr_lo"][16] == 3 and state["gpr_lo"][2] == 3, state
                    assert state["gpr_lo"][3] == expected, state
                    assert "EE data patch toggle: field=2 active=0" in result.stdout
                    assert ("EE data patch toggle: field=3 active=1" in result.stdout) == bool(active)
                    assert (f"EE data patch toggle summary: completed={len(fields)} requested={len(fields)}"
                            in result.stdout), result.stdout
                    assert f"EE patch VSync summary: active=1 fields={field_count} words=1" in result.stdout
                    writes = field_count - 1 if active else 1
                    assert f"EE data patch VSync summary: fields={writes} writes=1" in result.stdout
                    assert result.stdout.count("EE patch VSync: activated") == 1
                    assert result.stdout.count("EE data patch VSync: activated") == 1
                    states.append(state)
                    traces.append([line for line in result.stdout.splitlines() if line.startswith("dispatch=")])
                    if name == "jit-idle":
                        counts = re.search(r"EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)",
                                           result.stderr)
                        assert counts and int(counts[1]) > 0 and int(counts[2]) > 0 and int(counts[3]) == 0
                assert traces[0] and traces[0] == traces[1] == traces[2]
                for state in states[1:]:
                    differences = list(report_differences(states[0], state))
                    assert not differences, differences
            # Exercise independent code and RAM bits in a single prepared
            # generation. Turn RAM off at field two, then switch to original
            # code while re-enabling RAM at field three.
            from prepare_ee_patch_jit import prepare_live_groups
            group_plan, status = prepare_live_groups(
                data, patch_file, ["code"], ["ram"], receipt, records)
            assert status["allowed"] == 3
            for second_mask, expected_code, expected_ram in (
                    (1, 3, 0x3456789a), (2, 2, 0x12345678)):
                control = root / f"groups-{second_mask}"
                control.mkdir()
                (control / "group-plan.txt").write_bytes(group_plan)
                (control / "request-1.txt").write_bytes(b"1\n")
                (control / "request-2.txt").write_bytes(f"{second_mask}\n".encode("ascii"))
                for ack in stage.glob("*/accepted.txt"):
                    ack.unlink()
                report = root / f"group-state-{second_mask}.json"
                result = run(base + arms[1][1] + [f"--patch-live-group-control={control}",
                             f"--report={report}"], 3, arms[1][2])
                state = architectural_report(report)
                assert state["gpr_lo"][16] == expected_code, state
                assert state["gpr_lo"][3] == expected_ram, state
                assert (control / "ack-0.txt").read_bytes() == b"3\n"
                assert (control / "ack-1.txt").read_bytes() == b"1\n"
                assert (control / "ack-2.txt").read_bytes() == f"{second_mask}\n".encode("ascii")
                if second_mask == 1:
                    # The RAM-only scheduled reference leaves the executable
                    # active and preserves the guest's intervening RAM store.
                    reference = architectural_report(root / "jit-0.json")
                    assert not list(report_differences(reference, state))
            for invalid in (["--patch-data-toggle-field=1"],
                            ["--patch-data-toggle-field=2", "--patch-data-toggle-field=2"],
                            ["--patch-data-toggle-field=2", "--patch-jit-toggle-field=3"]):
                result = run(base + arms[1][1] + invalid, 2, arms[1][2])
                assert "EE patch VSync: activated" not in result.stdout
            assert all(hashlib.sha256(path.read_bytes()).hexdigest() == digest
                       for path, digest in before.items())
            print("PASS: combined RAM toggle and sparse executable JIT, guest-store preservation, idle and AOT parity")
            return
        states, traces = [], []
        for name, options, settings in arms:
            for ack in stage.glob("*/accepted.txt"):
                ack.unlink()
            report = root / (name + ".json")
            result = run(base + options + [f"--report={report}"], 3, settings)
            state = architectural_report(report)
            assert state["gpr_lo"][16] == 3 and state["gpr_lo"][3] == 0x12345678, state
            assert state["gs_fields_started"] == 1, state
            assert result.stdout.count("EE patch VSync: activated") == 1, result.stdout
            assert result.stdout.count("EE data patch VSync: activated") == 1, result.stdout
            states.append(state)
            traces.append([line for line in result.stdout.splitlines() if line.startswith("dispatch=")])
            if name == "jit-idle":
                counts = re.search(r"EE idle skip: slices=(\d+) charged_instructions=(\d+) mispredictions=(\d+)",
                                   result.stderr)
                assert counts and int(counts[1]) > 0 and int(counts[2]) > 0 and int(counts[3]) == 0
        assert traces[0] and traces[0] == traces[1] == traces[2]
        for state in states[1:]:
            differences = list(report_differences(states[0], state))
            assert not differences, differences
        data_path.write_bytes(b"ps2-data-vsync-v1\n1\n00100040 4 26100009\n")
        rejected = run(base + arms[1][1], 2, arms[1][2])
        assert "EE patch VSync: activated" not in rejected.stdout
        assert "EE data patch VSync: activated" not in rejected.stdout
    print("PASS: combined RAM/executable patch JIT, idle acceleration, AOT parity and overlap refusal")


def verify_patch_jit_discovery(build, bridge):
    """Discover original-only code before and after the executable VBlank."""
    from prepare_ee_patch_jit import run_patch_discovery
    from ee_jit_discovery import DiscoveryJournal
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_IDLE_SKIP="0", PS2_PROFILE_HORIZON="0", PS2_HOST_AUDIO="0",
               PS2_EE_DIRECT_DISPATCH="1", PS2_EE_SUCCESSOR_LINKS="1",
               PS2_RTC_FIXED_UTC="1167609600")
    recomp = run_game.native_executable(build, "ee_recomp", "Release")
    runner = run_game.native_executable(build, "ee_game_runner", "Release")
    with TemporaryDirectory(prefix="ee-native-patch-discovery-") as temporary:
        root = Path(temporary).resolve()

        def run(command, expected=0, settings=env):
            result = subprocess.run([str(x) for x in command], env=settings,
                                    capture_output=True, text=True, timeout=120)
            assert result.returncode == expected, (command, result.returncode,
                                                    result.stdout, result.stderr)
            return result

        original = root / "original.elf"
        make_elf(original, 1)
        image = bytearray(original.read_bytes())
        image.extend(bytes(0x1b0 - len(image)))
        struct.pack_into("<I", image, 52 + 16, 0xb0)
        fixture = {8: 0x0c040020, 12: 0, 44: 0x0c040024, 48: 0,
                   52: 0x02001021, 56: 8, 60: 0,
                   128: 0x26100001, 132: 0x03e00008, 136: 0,
                   144: 0x26100004, 148: 0x03e00008, 152: 0}
        for offset, word in fixture.items():
            struct.pack_into("<I", image, 0x100 + offset, word)
        original.write_bytes(image)
        receipt, projected = projection_report(
            bytes(image), parse_pnach(b"[code]\npatch=1,EE,20100040,extended,26100002\n"),
            ["code"], normalize=True, project=True)
        patched = root / "patched.elf"
        patched.write_bytes(projected)
        libraries = {}
        for arm, elf, full in (("base", original, False), ("original", original, True),
                               ("patched", patched, True)):
            ir, objects = root / (arm + "-ir"), root / (arm + "-objects")
            library = root / (arm + (".dll" if sys.platform == "win32" else ".so"))
            entries = "0x100008,0x100040" + (",0x100080,0x100090" if full else "")
            run([recomp, elf, ir, f"--functions={entries}"])
            run([sys.executable, ROOT / "tools_r5900/verify_ir.py", ir / "*.ll",
                 f"--emit-dir={objects}", "--emit-opt=0", "--jobs=1"])
            run([sys.executable, ROOT / "tools_r5900/link_native_objects.py",
                 ir / "ee_functions.json", objects, library,
                 "--source-root", ROOT / "r5900", "--data-dispatch"])
            libraries[arm] = library
        metadata_path = root / "base-ir/ee_functions.json"
        metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
        assert not run_game.covered_pcs(metadata) & {0x100080, 0x100090}
        stage = root / "stage"
        records = stage_replacements(stage, projected, receipt, metadata, recomp, run)
        journal = DiscoveryJournal(root / "journal.json", original, {})
        common = ["--hle-startup", "--kseg-ram", "--sif-poll-limit=2048",
                  "--loop-budget=1000000", "--loop-yield-resumes=16",
                  "--memcard-discard-writes", "--trace", "--max-dispatches=2048",
                  f"--patch-vsync-plan={stage / 'vsync.txt'}"]
        aot_report, jit_report = root / "aot.json", root / "jit.json"
        control = run([runner, original, libraries["original"], *common,
                       f"--patch-vsync-library={libraries['patched']}", f"--report={aot_report}"], 3)
        command = [runner, original, libraries["base"], *common,
                   f"--patch-vsync-jit={stage}", f"--report={jit_report}"]
        before = {path: path.read_bytes() for path in (metadata_path, libraries["base"])}
        def validate():
            assert all(path.read_bytes() == raw for path, raw in before.items())
        code = run_patch_discovery(command, dict(env, PS2_EE_JIT_LIBRARY=str(bridge)),
                                   root / "discovery", 2, recomp, original, metadata_path,
                                   metadata, records, journal, run, validate, timeout_seconds=120)
        assert code == 3
        assert sorted(journal.entries) == [0x100080, 0x100090], journal.entries
        assert all(pc not in {word for record in records for word, _ in record["words"]}
                   for entry in journal.entries.values() for pc, _ in entry["words"])
        assert all(path.read_bytes() == raw for path, raw in before.items())
        a, b = architectural_report(aot_report), architectural_report(jit_report)
        assert a["gpr_lo"][16] == b["gpr_lo"][16] == 7, (a, b)
        differences = list(report_differences(a, b))
        assert not differences, differences
        assert control.stdout.count("EE patch VSync: activated") == 1
    print("PASS: ordinary original-only JIT discoveries across patch VBlank, AOT parity and journal isolation")


def verify_patch_jit_toggle(build, bridge):
    """Restore original code on field two, then reactivate on field three."""
    from prepare_ee_patch_jit import certify_toggle_fields
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("PS2_", "SDBZ_", "EE_WEBGPU_"))}
    env.update(PS2_IDLE_SKIP="0", PS2_PROFILE_HORIZON="0", PS2_HOST_AUDIO="0",
               PS2_EE_DIRECT_DISPATCH="1", PS2_EE_SUCCESSOR_LINKS="1",
               PS2_RTC_FIXED_UTC="1167609600")
    recomp = run_game.native_executable(build, "ee_recomp", "Release")
    runner = run_game.native_executable(build, "ee_game_runner", "Release")
    for long_loop, fields, expected in ((False, [2], 2), (True, [2, 3], 3)):
        with TemporaryDirectory(prefix="ee-native-patch-toggle-") as temporary:
            root = Path(temporary).resolve()

            def run(command, expected=0, settings=env):
                result = subprocess.run([str(x) for x in command], env=settings,
                                        capture_output=True, text=True, timeout=120)
                assert result.returncode == expected, (command, result.returncode,
                                                        result.stdout, result.stderr)
                return result

            original = root / "original.elf"
            make_elf(original, 1)
            if long_loop:
                image = bytearray(original.read_bytes())
                struct.pack_into("<I", image, 0x110, 0x3c080080)
                original.write_bytes(image)
            receipt, projected = projection_report(
                original.read_bytes(), parse_pnach(b"[code]\npatch=1,EE,20100040,extended,26100002\n"),
                ["code"], normalize=True, project=True)
            patched = root / "patched.elf"
            patched.write_bytes(projected)
            libraries = {}
            for arm, elf in (("original", original), ("patched", patched)):
                ir, objects = root / (arm + "-ir"), root / (arm + "-objects")
                library = root / (arm + (".dll" if sys.platform == "win32" else ".so"))
                run([recomp, elf, ir])
                run([sys.executable, ROOT / "tools_r5900/verify_ir.py", ir / "*.ll",
                     f"--emit-dir={objects}", "--emit-opt=0", "--jobs=1"])
                run([sys.executable, ROOT / "tools_r5900/link_native_objects.py",
                     ir / "ee_functions.json", objects, library,
                     "--source-root", ROOT / "r5900", "--data-dispatch"])
                libraries[arm] = library
            metadata = json.loads((root / "original-ir/ee_functions.json").read_text(encoding="utf-8"))
            stage = root / "stage"
            records = stage_replacements(stage, projected, receipt, metadata, recomp, run)
            certify_toggle_fields(fields, receipt, records)
            base = [runner, original, libraries["original"], "--hle-startup", "--kseg-ram",
                    "--sif-poll-limit=2048", "--loop-budget=1000000", "--loop-yield-resumes=16",
                    "--memcard-discard-writes", "--trace", "--max-dispatches=2048"]
            plan = [f"--patch-vsync-plan={stage / 'vsync.txt'}"]
            control = base + (plan + [f"--patch-vsync-library={libraries['patched']}"] if long_loop else [])
            aot_report = root / "aot.json"
            a = run(control + [f"--report={aot_report}"], 3)
            jit = base + plan + [f"--patch-vsync-jit={stage}"]
            settings = dict(env, PS2_EE_JIT_LIBRARY=str(bridge))
            jit_report = root / "jit.json"
            b = run(jit + [f"--patch-jit-toggle-field={field}" for field in fields] +
                    [f"--report={jit_report}"], 3, settings)
            a_state, b_state = architectural_report(aot_report), architectural_report(jit_report)
            assert a_state["gpr_lo"][16] == b_state["gpr_lo"][16] == expected, (a_state, b_state)
            differences = list(report_differences(a_state, b_state))
            assert not differences, differences
            assert [line for line in a.stdout.splitlines() if line.startswith("dispatch=")] == [
                line for line in b.stdout.splitlines() if line.startswith("dispatch=")]
            assert "EE patch JIT toggle: field=1 active=1" in b.stdout
            assert "EE patch JIT toggle: field=2 active=0" in b.stdout
            if long_loop:
                assert "EE patch JIT toggle: field=3 active=1" in b.stdout
            assert f"EE patch JIT toggle summary: completed={len(fields)} requested={len(fields)}" in b.stdout
            live = root / "live-control"
            live.mkdir()
            for sequence, field in enumerate(fields, 1):
                (live / f"request-{sequence}.txt").write_bytes(b"0\n" if field == 2 else b"1\n")
            live_report = root / "live.json"
            result = run(jit + [f"--patch-live-code-control={live}", f"--report={live_report}"], 3, settings)
            assert not list(report_differences(b_state, architectural_report(live_report)))
            assert [line for line in result.stdout.splitlines() if line.startswith("dispatch=")] == [
                line for line in b.stdout.splitlines() if line.startswith("dispatch=")]
            assert (live / "ack-0.txt").read_bytes() == b"1\n"
            assert (live / "ack-1.txt").read_bytes() == b"0\n"
            if long_loop:
                assert (live / "ack-2.txt").read_bytes() == b"1\n"
            invalid = run(jit + ["--patch-jit-toggle-field=2", "--patch-jit-toggle-field=2"], 2, settings)
            assert "invalid or unordered patch JIT toggle field" in invalid.stderr
    print("PASS: reversible immediate-only patch JIT disable/reactivate at VBlank, AOT parity and schedule refusal")
