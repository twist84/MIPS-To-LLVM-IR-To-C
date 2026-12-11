"""Real ELF lowering and dispatch through the source-bound native generation."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import hashlib
import json
import os
import shutil
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools_r5900"), str(ROOT / "tests_r5900/tools")]
from test_recomp_discovery_cache import make_elf
from test_game_runner import make_call_elf
from test_ee_patch_vsync import make_elf as make_vsync_elf
import run_game
import shared_ee_ir
import audit_ps2_patch_spans as audit
import project_ps2_patches as project
import prepare_ps2_patch_runtime as patch_runtime
import prepare_ee_patch_jit as patch_jit
from prepare_ee_patch_jit import stage_replacements
from common.ps2_patches import parse_pnach, select_groups
from r5900_layout import game_identity


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()



def prepare_fixture_tools(root, tools):
    # Isolate mutable certificate manifests from other fixtures and the
    # repository. Copy only the source inputs needed for provenance.
    data_workspace = root / "file-data-source"
    data_tools = data_workspace / "tools_r5900"
    data_tools.mkdir(parents=True)
    for name in ("run_game.py", "verify_ir.py", "shared_ee_ir.py",
                 "link_native_objects.py", "native_alu_certificate.py"):
        shutil.copyfile(tools / name, data_tools / name)
    data_manifest = data_workspace / "common/ps2_patch_data_words.json"
    data_manifest.parent.mkdir()
    for name in ("ps2_patch_structural_rewrites.json", "ps2_patch_data_words.json"):
        shutil.copyfile(ROOT / "common" / name, data_manifest.parent / name)
    return data_workspace, data_tools, data_manifest


def run(args):
    result = subprocess.run([str(a) for a in args], capture_output=True,
                            encoding="utf-8", errors="replace", timeout=300)
    assert result.returncode == 0, result
    return result.stdout


def generation(cli, recomp, compiler, runner, bridge):
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"
    with tempfile.TemporaryDirectory(prefix="native-generation-") as temp:
        root = Path(temp).resolve()
        elf = root / "fixture.elf"
        make_elf(elf)
        image = bytearray(elf.read_bytes())
        for offset, word in ((0x108, 0x03e08021), (0x10c, 0x0c040010),
                             (0x110, 0x24840001), (0x114, 0x0c040018),
                             (0x118, 0x00441021), (0x11c, 0x0200f821),
                             (0x120, 0x24420001), (0x124, 0x03e00008), (0x128, 0),
                             (0x144, 0), (0x148, 0x03e00008), (0x14c, 0),
                             (0x160, 0x24420000), (0x164, 0x03e00008), (0x168, 0),
                             (0x1e0, 0x3f800000)):
            struct.pack_into("<I", image, offset, word)
        elf.write_bytes(image)
        work = root / "ee"
        ir = work / "ir"
        run([recomp, elf, ir])
        meta = ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(meta, elf)
        metadata = json.loads(meta.read_text(encoding="utf-8"))
        expected_policy = os.environ.get("BACKEND_EXPECTED_ARITHMETIC_POLICY")
        if expected_policy is not None:
            assert metadata["arithmetic_policy"] == expected_policy
            for executable in (recomp, runner):
                assert run([executable, "--arithmetic-policy"]).strip() == expected_policy
        hashes = {fn["ir_path"]: digest(ir / fn["ir_path"]) for fn in metadata["functions"]}
        shared_ee_ir.publish(meta, run_game.ir_generation_inputs(elf, source, recomp), hashes)
        provenance = ir / ".shared-ir-provenance.json"
        original_meta, original_provenance = meta.read_bytes(), provenance.read_bytes()
        exe = root / "dispatch.exe"
        flags = ["--rtlib=compiler-rt", "-fms-runtime-lib=dll", "-fuse-ld=lld",
                 "-Wl,/STACK:8388608"] if sys.platform == "win32" else ["-ldl"]
        run([compiler, "-std=c++23", "-O2", "-I", source / "include",
             "-I", source / "include/ee", "-I", source / "src/runtime",
             ROOT / "tests_llvm_to_c/ee_link_driver.cpp", *flags, "-o", exe])
        args = [cli, "prepare-generation", elf, meta, recomp, source, tools, compiler]
        transcript = None
        with shared_ee_ir.ir_lock(work):
            blocked = root / "blocked"
            result = subprocess.run([str(a) for a in [*args, blocked, 2, 2]], capture_output=True)
            assert result.returncode != 0 and b"lock" in result.stderr and not blocked.exists()
        for profile in (0, 2, 5):
            dest = root / f"generation-{profile}"
            receipt = json.loads(run([*args, dest, profile, 2]))
            assert receipt == json.loads((dest / "generation.json").read_text())
            assert receipt["inputs"]["ir_hashes"] == hashes
            if "arithmetic_policy" in metadata:
                assert receipt["inputs"]["arithmetic_policy"] == metadata["arithmetic_policy"]
            assert receipt["inputs"]["map_sha256"] == shared_ee_ir.map_digest(metadata)
            assert receipt["profile"] == profile and not receipt["runtime_launch_allowed"]
            library = dest / receipt["library"]
            assert digest(library) == receipt["library_sha256"]
            output = run([exe, library])
            assert len(output.splitlines()) == 64
            if transcript is None:
                transcript = output
            else:
                assert output == transcript, f"profile {profile} dispatch diverged"
        def select(command, profile, *extra, ok=True):
            result = subprocess.run([str(a) for a in [cli, command, elf, meta, recomp,
                source, tools, compiler, root, profile, *extra]], capture_output=True,
                encoding="utf-8", errors="replace")
            assert result.returncode == (0 if ok else 1), result
            return json.loads(result.stdout) if ok else None

        first, second = root / "generation-0", root / "generation-2"
        active = root / "native-active.json"
        select("activate-generation", 0, first.name, digest(first / "generation.json"))
        saved = active.read_bytes()
        assert select("check-active", 0)["pointer"]["generation"] == first.name
        select("activate-generation", 2, second.name, "0" * 64, ok=False)
        assert active.read_bytes() == saved
        with shared_ee_ir.ir_lock(work):
            select("activate-generation", 2, second.name, digest(second / "generation.json"), ok=False)
        assert active.read_bytes() == saved
        select("activate-generation", 2, second.name, digest(second / "generation.json"))
        assert select("check-active", 2)["pointer"]["generation"] == second.name
        saved = active.read_bytes()
        linked = json.loads((first / "generation.json").read_text())
        library = first / linked["library"]
        original = library.read_bytes()
        library.write_bytes(b"corrupted")
        select("activate-generation", 0, first.name, digest(first / "generation.json"), ok=False)
        assert active.read_bytes() == saved
        library.write_bytes(original)
        select("activate-generation", 0, first.name, digest(first / "generation.json"))
        assert select("check-active", 0)["pointer"]["generation"] == first.name
        # The middle link plan reuses freshly authenticated canonical IR
        # hashes; both closing source verification and independent object
        # verification must remain effective even for same-size edits.
        active_before = active.read_bytes()
        module = ir / metadata["functions"][0]["ir_path"]
        row = json.loads((first / "batch/native-batch.json").read_text())["modules"][0]
        obj = first / "batch" / row["name"] / row["receipt"]["object"]
        for path in (module, obj):
            old = path.read_bytes()
            stamp = path.stat()
            path.write_bytes(bytes([old[0] ^ 1]) + old[1:])
            os.utime(path, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
            select("check-active", 0, ok=False)
            assert active.read_bytes() == active_before
            path.write_bytes(old)
        assert select("check-active", 0)["pointer"]["generation"] == first.name
        # Exercise the existing runner, not just the ABI driver.
        session = root / "supervised session"
        direct = root / "direct session"
        direct.mkdir()
        report = direct / "runner-report.json"
        env = {k: v for k, v in os.environ.items()
               if not k.upper().startswith(("PS2_", "EE_WEBGPU_")) and k.upper() != "LLVM_PROFILE_FILE"}
        env["PS2_HOST_AUDIO"] = "0"
        direct_run = subprocess.run([str(runner), str(elf), str(library),
            "--max-dispatches=16", "--loop-budget=0", "--loop-yield-resumes=0",
            "--memcard-discard-writes", f"--report={report}"], cwd=direct, env=env,
            capture_output=True, timeout=120)
        assert report.is_file(), direct_run.stderr
        launch = [cli, "run-active", elf, meta, recomp, source, tools, compiler,
                  root, 0, runner, digest(runner)]
        def execute(path, args=launch, ok=True):
            result = subprocess.run([str(a) for a in [*args, path, 16, 120000]],
                capture_output=True, encoding="utf-8", errors="replace", timeout=180)
            assert result.returncode == (0 if ok else 1), result
            return json.loads(result.stdout) if ok else None
        with shared_ee_ir.ir_lock(work):
            execute(root / "blocked launch", ok=False)
        assert not (root / "blocked launch").exists()
        execute(root / "wrong runner", [*launch[:-1], "0" * 64], ok=False)
        assert not (root / "wrong runner").exists()
        session_receipt = execute(session)
        assert session_receipt == json.loads((session / "session.json").read_text())
        assert not session_receipt["timed_out"]
        if "arithmetic_policy" in metadata:
            policy = metadata["arithmetic_policy"]
            assert session_receipt["runner_environment"]["PS2_EE_ARITHMETIC_POLICY"] == policy
            for name in ("ee-arithmetic-policy.log", "runner-arithmetic-policy.log"):
                assert (session / name).read_text().strip() == policy
            assert int((session / "runner-vu1-aot-abi.log").read_text()) == (
                {
                    "strict-booth-v1": 20,
                    "full-significand-native-root-conversion-add-mac-v5": 0x80000018,
                    "native-direct-mul-v6": 0x80000019,
                    "native-mixed-add-v7": 0x8000001A,
                    "native-estimate-x86-64-v8r1": 0x8000001D,
                    "native-efu-x86-64-v9r1": 0x8000001E,
                }[policy])
        assert session_receipt["exit_code"] == direct_run.returncode
        assert session_receipt["report"]["sha256"] == digest(session / "runner-report.json")
        assert session_receipt["log_sha256"] == digest(session / "runner.log")
        actual = json.loads((session / "runner-report.json").read_text())
        expected = json.loads(report.read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual[key] == expected[key], key
        # The report writer may move between translation units, but the
        # serialized schema and diagnostic sections are runner contracts.
        for result in (actual, expected):
            assert result["schema"] == "ee-game-run-report-v1"
            assert result["snapshot_kind"] == "stopped"
            assert result["m2_gif_gs"]["schema"] == "ee-m2-gif-gs-v1"
            assert result["m2_gif_paths"]["schema"] == "ee-gif-path-provenance-v1"
            assert result["m2_vif1_producer"]["schema"] == "ee-vif1-graphics-producer-v1"
            assert {"m2_iop_sio2", "syscall_history", "vu1_aot", "vu1_worker",
                    "runtime_profile"} <= result.keys()
        # Fixed-generation RAM-only supervision: same runner and authenticated
        # original code. Compare plan bytes with the legacy ownership audit.
        patches = root / "patches"
        patches.mkdir()
        _, identity = game_identity(elf)
        pnach = patches / (identity["crc"] + ".pnach")
        pnach.write_text("gametitle=Fixture\n[RAM]\npatch=1,EE,00300000,word,12345678\n"
                         "patch=1,EE,00300004,byte,00000012\n"
                         "[Code]\npatch=1,EE,00100040,word,24020009\n"
                         "[Boot]\npatch=0,EE,00300000,word,12345678\n", encoding="utf-8")
        patch_args = list(launch)
        patch_args[1] = "run-active-data"
        def patch_run(path, group, sha=None, ok=True):
            result = subprocess.run([str(a) for a in [*patch_args, path, 16, 120000,
                patches, sha or digest(pnach), group]], capture_output=True,
                encoding="utf-8", errors="replace", timeout=180)
            assert result.returncode == (0 if ok else 1), result
            return json.loads(result.stdout) if ok else None
        for group in ("Code", "Boot", "Unknown"):
            bad = root / ("bad-patch-" + group)
            patch_run(bad, group, ok=False)
            assert not bad.exists()
        patch_run(root / "wrong-patch", "RAM", "0" * 64, ok=False)
        assert not (root / "wrong-patch").exists()
        patched = root / "patched-session"
        patched_receipt = patch_run(patched, "RAM")
        expected_plan = audit.data_plan_bytes(audit.classify(elf.read_bytes(),
            select_groups(parse_pnach(pnach.read_bytes()), ["RAM"]), metadata))
        assert (patched / "data-vsync.txt").read_bytes() == expected_plan
        assert patched_receipt["data_patch"]["plan_sha256"] == digest(patched / "data-vsync.txt")
        assert not patched_receipt["timed_out"]
        patched_log = (patched / "runner.log").read_text(errors="replace")
        assert "EE data patch VSync: 2 writes prepared (inactive)" in patched_log, patched_log
        assert "EE data patch VSync summary:" in patched_log, patched_log
        # Same bounded run with the existing runner's direct plan arguments.
        patch_direct_report = root / "patched-direct-report.json"
        patch_direct = subprocess.run([str(runner), str(elf), str(library),
            "--max-dispatches=16", "--loop-budget=0", "--loop-yield-resumes=0",
            "--memcard-discard-writes", "--hle-startup", "--ee-clock=reference-compat",
            "--kseg-ram", f"--patch-data-vsync-plan={patched / 'data-vsync.txt'}",
            f"--report={patch_direct_report}"], cwd=root, env=env, capture_output=True, timeout=120)
        assert patch_direct_report.is_file(), patch_direct.stderr
        assert patched_receipt["exit_code"] == patch_direct.returncode
        actual = json.loads((patched / "runner-report.json").read_text())
        expected = json.loads(patch_direct_report.read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual[key] == expected[key], key
        code_session = root / "code-session"
        code_args = list(patch_args)
        code_args[1] = "run-active-code"
        code_receipt = json.loads(run([*code_args, code_session, 16, 120000,
                                      patches, digest(pnach), "Code"]))
        projection, projected_image = project.projection_report(elf.read_bytes(),
            parse_pnach(pnach.read_bytes()), ["Code"], normalize=True, project=True)
        assert (code_session / "code-vsync.txt").read_bytes() == patch_runtime.plan_bytes(projection)
        assert (code_session / "projected/patched.elf").read_bytes() == projected_image
        assert code_receipt["code_patch"]["plan_sha256"] == digest(code_session / "code-vsync.txt")
        assert code_receipt["projected_link"]["reused_runtime_objects"] == 7
        assert not code_receipt["timed_out"]
        code_log = (code_session / "runner.log").read_text(errors="replace")
        assert "EE patch VSync:" in code_log and "EE patch VSync summary:" in code_log, code_log
        code_direct_report = root / "code-direct-report.json"
        code_direct = subprocess.run([str(runner), str(elf), str(library),
            "--max-dispatches=16", "--loop-budget=0", "--loop-yield-resumes=0",
            "--memcard-discard-writes", "--hle-startup", "--ee-clock=reference-compat",
            "--kseg-ram", f"--patch-vsync-plan={code_session / 'code-vsync.txt'}",
            f"--patch-vsync-library={code_receipt['projected_link']['library']}",
            f"--report={code_direct_report}"], cwd=root, env=env, capture_output=True, timeout=120)
        assert code_direct_report.is_file(), code_direct.stderr
        assert code_receipt["exit_code"] == code_direct.returncode
        actual = json.loads((code_session / "runner-report.json").read_text())
        expected = json.loads(code_direct_report.read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual[key] == expected[key], key
        for group in ("RAM", "Boot", "Unknown"):
            bad = root / ("bad-code-" + group)
            result = subprocess.run([str(x) for x in [*code_args, bad, 16, 120000,
                patches, digest(pnach), group]], capture_output=True)
            assert result.returncode != 0 and not bad.exists()
        # Sparse lowering must retain the complete function map without
        # writing the unaffected original IR into the patch directory.
        sparse_session = root / "sparse-session"
        sparse_args = list(code_args)
        sparse_args[1] = "run-active-code-sparse"
        sparse = json.loads(run([*sparse_args, sparse_session, 16, 120000,
                                 patches, digest(pnach), "Code"]))
        assert sparse["code_patch"] == code_receipt["code_patch"]
        assert sparse["projected_link"]["sparse_lowering"]
        assert sparse["projected_link"]["lowered_functions"] == 1
        assert sparse["projected_link"]["total_functions"] == len(metadata["functions"])
        assert sparse["projected_link"]["reused_guest_objects"] >= len(metadata["functions"]) - 1
        assert sparse["projected_link"]["reused_runtime_objects"] == 7
        assert len(list((sparse_session / "projected/ir").glob("*.ll"))) == 1
        # Compare all module hashes, including unchanged original IR,
        # against the independently full-lowered projected generation.
        def batch_hashes(session):
            record = json.loads((session / "projected/batch/native-batch.json").read_text())
            return {row["name"]: row["receipt"]["ir_sha256"] for row in record["modules"]}
        assert batch_hashes(sparse_session) == batch_hashes(code_session)
        # This short fixture may end before VSync. Run both projected
        # libraries against the projected ELF directly as well, so the
        # changed instructions actually execute in the comparison.
        projected_results = []
        for label, receipt, folder in (("full", code_receipt, code_session),
                                       ("sparse", sparse, sparse_session)):
            out = root / (label + "-projected-report.json")
            result = subprocess.run([str(runner), str(folder / "projected/patched.elf"),
                receipt["projected_link"]["library"], "--max-dispatches=16",
                "--loop-budget=0", "--loop-yield-resumes=0", "--memcard-discard-writes",
                f"--report={out}"], cwd=root, env=env, capture_output=True, timeout=120)
            assert out.is_file(), result.stderr
            projected_results.append((result.returncode, json.loads(out.read_text())))
        assert projected_results[0][0] == projected_results[1][0]
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert projected_results[0][1][key] == projected_results[1][1][key], key
        assert projected_results[0][1]["gpr_lo"][2] != actual["gpr_lo"][2]
        # True sparse AOT: only the affected owner is linked, with the
        # runner's own exact-word admission and acknowledgement protocol.
        overlay_session = root / "overlay-session"
        overlay_args = list(code_args)
        overlay_args[1] = "run-active-overlay"
        overlay = json.loads(run([*overlay_args, overlay_session, 16, 120000,
                                  patches, digest(pnach), "Code"]))
        assert overlay["code_patch"] == code_receipt["code_patch"]
        link = overlay["projected_link"]
        assert link["overlay"] and link["linked_functions"] == link["lowered_functions"] == 1
        assert link["reused_runtime_objects"] == 7
        # Object names follow the IR filename, not the exported host symbol.
        owner_rows = [fn for fn in metadata["functions"] if int(fn["vaddr"], 0) == 0x00100040]
        assert len(owner_rows) == 1, owner_rows
        owner_name = Path(owner_rows[0]["ir_path"]).stem
        assert owner_rows[0]["host_symbol"] == "ee_fn_00100040"
        expected_overlay_hashes = {owner_name: batch_hashes(code_session)[owner_name]}
        assert batch_hashes(overlay_session) == expected_overlay_hashes, (
            batch_hashes(overlay_session), expected_overlay_hashes)
        assert not overlay["timed_out"] and overlay["report"] is not None, (overlay, (overlay_session / "runner.log").read_text(errors="replace"))
        assert "EE sparse AOT: 1 projected owners admitted" in (overlay_session / "runner.log").read_text(errors="replace")
        stage = overlay_session / "projected/admission"
        assert (stage / "inventory.txt").read_bytes() == b"EE_PATCH_JIT_V1\n1\n1048640\n"
        assert (stage / "owner-00100040/accepted.txt").read_bytes() == b"1048640\n"
        assert digest(Path(link["admission"]["library"])) == link["library_sha256"]
        # Direct-dispatch baseline has the same flags as overlay execution.
        baseline_report = root / "overlay-baseline-report.json"
        direct_env = dict(env, PS2_EE_DIRECT_DISPATCH="1")
        baseline_result = subprocess.run([str(runner), str(elf), str(library),
            "--max-dispatches=16", "--loop-budget=0", "--loop-yield-resumes=0",
            "--memcard-discard-writes", "--hle-startup", "--ee-clock=reference-compat",
            "--kseg-ram", f"--patch-vsync-plan={code_session / 'code-vsync.txt'}",
            f"--patch-vsync-library={code_receipt['projected_link']['library']}",
            f"--report={baseline_report}"], cwd=root, env=direct_env, capture_output=True, timeout=120)
        assert baseline_report.is_file(), baseline_result.stderr
        expected_overlay = json.loads(baseline_report.read_text())
        actual_overlay = json.loads((overlay_session / "runner-report.json").read_text())
        assert overlay["exit_code"] == baseline_result.returncode
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual_overlay[key] == expected_overlay[key], key
        assert not overlay["patch_stage_cache"]["hit"]
        overlay_key = overlay["patch_stage_cache"]["key"]
        overlay_cache = root / "patch-aot-stages" / overlay_key[:32]
        assert json.loads((overlay_cache / "manifest.json").read_text())["key"] == overlay_key
        assert not list(overlay_cache.rglob("accepted.txt"))
        overlay_warm_session = root / "overlay-warm"
        overlay_warm = json.loads(run([*overlay_args, overlay_warm_session, 16, 120000,
                                       patches, digest(pnach), "Code"]))
        assert overlay_warm["patch_stage_cache"] == {"key": overlay_key, "hit": True}
        assert overlay_warm["projected_link"]["library_sha256"] == link["library_sha256"]
        assert Path(overlay_warm["projected_link"]["library"]).parent == overlay_warm_session / "projected/link"
        assert not (overlay_warm_session / "projected/recompiler.log").exists()
        assert batch_hashes(overlay_warm_session) == expected_overlay_hashes
        assert (overlay_warm_session / "projected/admission/owner-00100040/accepted.txt").read_bytes() == b"1048640\n"
        warm_report = json.loads((overlay_warm_session / "runner-report.json").read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert warm_report[key] == actual_overlay[key], key
        cached_overlay = overlay_cache / "native-overlay" / Path(link["admission"]["library"]).name
        saved_overlay = cached_overlay.read_bytes()
        try:
            cached_overlay.write_bytes(saved_overlay + b"corrupt")
            denied_overlay = root / "bad-overlay-cache"
            result = subprocess.run([str(x) for x in [*overlay_args, denied_overlay, 16, 120000,
                patches, digest(pnach), "Code"]], capture_output=True)
            assert result.returncode != 0 and not (denied_overlay / "runner.log").exists(), result
        finally:
            cached_overlay.write_bytes(saved_overlay)
        # ORC consumes the same owner inventory and exact-word plans,
        # materializing only the changed IR through the native bridge.
        jit_session = root / "jit-session"
        jit_args = list(code_args)
        jit_args[1] = "run-active-jit"
        jit = json.loads(run([*jit_args, jit_session, 16, 120000, patches,
                              digest(pnach), bridge, digest(bridge), "Code"]))
        assert jit["code_patch"] == overlay["code_patch"]
        assert jit["orc_bridge_sha256"] == digest(bridge)
        assert jit["projected_link"]["jit"] and jit["projected_link"]["linked_functions"] == 0
        assert not (jit_session / "projected/batch").exists()
        assert not (jit_session / "projected/link").exists()
        jit_stage = jit_session / "projected/admission"
        assert (jit_stage / "inventory.txt").read_bytes() == (stage / "inventory.txt").read_bytes()
        owner = "owner-00100040"
        assert (jit_stage / owner / "plan.txt").read_bytes() == (stage / owner / "plan.txt").read_bytes()
        assert (jit_stage / owner / "accepted.txt").read_bytes() == b"1048640\n"
        assert digest(jit_stage / owner / "module.ll") == batch_hashes(overlay_session)[owner_name]
        assert "EE patch JIT: 1 replacement owners prepared" in (jit_session / "runner.log").read_text(errors="replace")
        assert not jit["timed_out"] and jit["exit_code"] == overlay["exit_code"], (jit, (jit_session / "runner.log").read_text(errors="replace"))
        actual_jit = json.loads((jit_session / "runner-report.json").read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual_jit[key] == actual_overlay[key], key
        # A warm exact selection restores only the runner inputs and
        # re-admits them. A corrupt cached file must fail closed.
        assert not jit["patch_stage_cache"]["hit"]
        cache_key = jit["patch_stage_cache"]["key"]
        cached_stage = root / "patch-orc-stages" / cache_key[:32]
        assert json.loads((cached_stage / "manifest.json").read_text())["key"] == cache_key
        assert not list(cached_stage.rglob("accepted.txt"))
        assert not (cached_stage / "recompiler.log").exists()
        warm_session = root / "jit-warm-session"
        warm = json.loads(run([*jit_args, warm_session, 16, 120000, patches,
                              digest(pnach), bridge, digest(bridge), "Code"]))
        assert warm["patch_stage_cache"] == {"key": cache_key, "hit": True}
        assert warm["projected_link"] == jit["projected_link"]
        assert warm["orc_object_cache"] == jit["orc_object_cache"]
        object_cache = Path(warm["orc_object_cache"])
        assert list(object_cache.glob("*.obj"))
        namespace = object_cache / "identity.json"
        saved_namespace = namespace.read_bytes()
        namespace_receipt = json.loads(saved_namespace)
        assert len(namespace_receipt["key"]) == 64 and namespace_receipt["key"][:24] == object_cache.name
        try:
            namespace.write_text(json.dumps(dict(namespace_receipt, key="0" * 64)), encoding="utf-8")
            denied_namespace = root / "bad-orc-namespace"
            denied = subprocess.run([str(x) for x in [*jit_args, denied_namespace, 16, 120000,
                patches, digest(pnach), bridge, digest(bridge), "Code"]], capture_output=True)
            assert denied.returncode != 0 and not (denied_namespace / "runner.log").exists(), denied
        finally:
            namespace.write_bytes(saved_namespace)
        cold_log = (jit_session / "runner.log").read_text(errors="replace")
        warm_log = (warm_session / "runner.log").read_text(errors="replace")
        assert "EE ORC object cache: hits=0 misses=1 writes=1 " in cold_log, cold_log
        assert "EE ORC object cache: hits=1 misses=0 writes=0 " in warm_log, warm_log
        assert not (warm_session / "projected/recompiler.log").exists()
        assert (warm_session / "projected/admission" / owner / "accepted.txt").read_bytes() == b"1048640\n"
        warm_report = json.loads((warm_session / "runner-report.json").read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert warm_report[key] == actual_jit[key], key
        cached_module = cached_stage / "admission" / owner / "module.ll"
        saved_module = cached_module.read_bytes()
        try:
            cached_module.write_bytes(saved_module + b"\n; altered cache\n")
            denied_cache = root / "bad-stage-cache"
            result = subprocess.run([str(x) for x in [*jit_args, denied_cache, 16, 120000,
                patches, digest(pnach), bridge, digest(bridge), "Code"]], capture_output=True)
            assert result.returncode != 0 and not (denied_cache / "runner.log").exists(), result
        finally:
            cached_module.write_bytes(saved_module)
        denied_bridge = root / "bad-bridge"
        result = subprocess.run([str(x) for x in [*jit_args, denied_bridge, 16, 120000,
            patches, digest(pnach), bridge, "0" * 64, "Code"]], capture_output=True)
        assert result.returncode != 0 and not denied_bridge.exists()
        # B7d-c3b: replace ADDIU with ORI (same registers, different
        # immediate semantics). Full projection is the independent IR
        # reference; the sparse overlay and ORC must admit the same owner.
        old_pnach = pnach.read_bytes()
        try:
            pnach.write_bytes(old_pnach.replace(b"24020009", b"34028009"))
            alu_full_session = root / "alu-full"
            alu_full = json.loads(run([*code_args, alu_full_session, 16, 120000,
                                       patches, digest(pnach), "Code"]))
            alu_overlay_session = root / "alu-overlay"
            alu_overlay = json.loads(run([*overlay_args, alu_overlay_session, 16, 120000,
                                          patches, digest(pnach), "Code"]))
            alu_jit_session = root / "alu-jit"
            alu_jit = json.loads(run([*jit_args, alu_jit_session, 16, 120000,
                                      patches, digest(pnach), bridge, digest(bridge), "Code"]))
            assert alu_full["code_patch"] == alu_overlay["code_patch"] == alu_jit["code_patch"]
            alu_projection, alu_image = project.projection_report(elf.read_bytes(),
                parse_pnach(pnach.read_bytes()), ["Code"], normalize=True, project=True)
            assert (alu_full_session / "projected/patched.elf").read_bytes() == alu_image
            assert (alu_jit_session / "code-vsync.txt").read_bytes() == patch_runtime.plan_bytes(alu_projection)
            alu_hash = batch_hashes(alu_full_session)[owner_name]
            assert alu_hash != batch_hashes(code_session)[owner_name]
            assert batch_hashes(alu_overlay_session) == {owner_name: alu_hash}
            alu_stage = alu_jit_session / "projected/admission"
            alu_overlay_stage = alu_overlay_session / "projected/admission"
            assert digest(alu_stage / owner / "module.ll") == alu_hash
            assert (alu_stage / "inventory.txt").read_bytes() == (stage / "inventory.txt").read_bytes()
            assert (alu_stage / owner / "plan.txt").read_bytes() == (alu_overlay_stage / owner / "plan.txt").read_bytes()
            assert (alu_stage / owner / "accepted.txt").read_bytes() == b"1048640\n"
            assert (alu_overlay_stage / owner / "accepted.txt").read_bytes() == b"1048640\n"
            assert alu_jit["projected_link"]["linked_functions"] == 0
            assert alu_overlay["projected_link"]["linked_functions"] == 1
            assert not alu_jit["timed_out"] and not alu_overlay["timed_out"]
            assert alu_jit["exit_code"] == alu_overlay["exit_code"]
            alu_reports = [json.loads((session / "runner-report.json").read_text())
                           for session in (alu_jit_session, alu_overlay_session)]
            for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                        "guest_instruction_attempts", "gpr_lo", "history"):
                assert alu_reports[0][key] == alu_reports[1][key], key
            # Control transfers, register changes, and malformed LUI encodings
            # remain outside the immediate-ALU gate.
            for label, value in (("branch", b"10000001"), ("register", b"34030009"),
                                 ("invalid-lui", b"3c220009")):
                pnach.write_bytes(old_pnach.replace(b"24020009", value))
                denied = root / ("sparse-denied-" + label)
                result = subprocess.run([str(x) for x in [*sparse_args, denied, 16, 120000,
                    patches, digest(pnach), "Code"]], capture_output=True)
                assert result.returncode != 0 and not denied.exists()
        finally:
            pnach.write_bytes(old_pnach)
        # B7d-c3b: boot writes use the runner's existing V3 timing plan.
        # The image is identical to the independently full-lowered Code
        # fixture, but the patched owner must execute before the first VBlank.
        try:
            pnach.write_bytes(old_pnach + b"[BootCode]\npatch=0,EE,00100040,word,24020009\n"
                              b"[BootMixed]\npatch=0,EE,00100040,word,24020009\n"
                              b"patch=1,EE,00100010,word,24840002\n"
                              b"[BootShared]\npatch=0,EE,00100010,word,24840002\n"
                              b"patch=1,EE,00100020,word,24420002\n"
                              b"[BootNoChange]\npatch=0,EE,00100040,word,24020007\n"
                              b"[BootStraight]\npatch=0,EE,00100040,word,00000000\n"
                              b"patch=0,EE,00100044,word,24020009\n"
                              b"[BootBranch]\npatch=0,EE,00100040,word,10000001\n"
                              b"[LiveNop]\npatch=1,EE,00100040,word,00000000\n")
            # The full-library VSync and full-link sparse paths do not
            # implement pre-execution dispatch selection.
            for label, args in (("full", code_args), ("sparse", sparse_args)):
                denied = root / ("boot-denied-" + label)
                result = subprocess.run([str(x) for x in [*args, denied, 16, 120000,
                    patches, digest(pnach), "BootCode"]], capture_output=True)
                assert result.returncode != 0 and not denied.exists()
            boot_reports = []
            for label, args, extra in (("overlay", overlay_args, []),
                                       ("jit", jit_args, [bridge, digest(bridge)])):
                boot_session = root / ("boot-" + label)
                boot = json.loads(run([*args, boot_session, 16, 120000,
                                       patches, digest(pnach), *extra, "BootCode"]))
                assert (boot_session / "code-vsync.txt").read_bytes() == (
                    b"ps2-executable-vsync-v3\n1\n00100040 24020007 24020009 ffffffff 0\n")
                assert (boot_session / "projected/patched.elf").read_bytes() == projected_image
                boot_stage = boot_session / "projected/admission"
                assert (boot_stage / owner / "accepted.txt").read_bytes() == b"1048640\n"
                assert (boot_stage / owner / "plan.txt").read_bytes() == (stage / owner / "plan.txt").read_bytes()
                if label == "jit":
                    assert digest(boot_stage / owner / "module.ll") == batch_hashes(code_session)[owner_name]
                else:
                    assert batch_hashes(boot_session) == expected_overlay_hashes
                assert not boot["timed_out"]
                assert "EE boot patch: activated before guest execution, dispatch=0" in (
                    boot_session / "runner.log").read_text(errors="replace")
                boot_reports.append((boot["exit_code"],
                    json.loads((boot_session / "runner-report.json").read_text())))
            assert boot_reports[0][0] == boot_reports[1][0]
            for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                        "guest_instruction_attempts", "gpr_lo", "history"):
                assert boot_reports[0][1][key] == boot_reports[1][1][key], key
            # Compare actual boot-patched arithmetic with independently
            # full-projected execution, not just the admission acknowledgement.
            assert boot_reports[0][1]["gpr_lo"][2] == projected_results[0][1]["gpr_lo"][2]
            assert boot_reports[0][1]["gpr_lo"][2] != actual_overlay["gpr_lo"][2]
            # Move the immediate into the adjacent owned NOP without
            # changing the CFG. Both replacements are boot-only.
            straight_reports = []
            for label, args, extra in (("overlay", overlay_args, []),
                                       ("jit", jit_args, [bridge, digest(bridge)])):
                straight_session = root / ("boot-straight-" + label)
                straight = json.loads(run([*args, straight_session, 16, 120000,
                    patches, digest(pnach), *extra, "BootStraight"]))
                assert not straight["timed_out"]
                assert (straight_session / "code-vsync.txt").read_bytes() == (
                    b"ps2-executable-vsync-v3\n2\n"
                    b"00100040 24020007 00000000 ffffffff 0\n"
                    b"00100044 00000000 24020009 ffffffff 0\n")
                assert "EE boot patch: activated before guest execution, dispatch=0" in (
                    straight_session / "runner.log").read_text(errors="replace")
                assert (straight_session / "projected/admission" / owner / "accepted.txt").is_file()
                report = json.loads((straight_session / "runner-report.json").read_text())
                assert report["gpr_lo"][2] == boot_reports[0][1]["gpr_lo"][2]
                straight_reports.append((straight["exit_code"], report))
            assert straight_reports[0][0] == straight_reports[1][0]
            for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                        "guest_instruction_attempts", "gpr_lo", "history"):
                assert straight_reports[0][1][key] == straight_reports[1][1][key], key
            for group in ("BootBranch", "LiveNop"):
                denied = root / ("boot-straight-denied-" + group)
                result = subprocess.run([str(x) for x in [*jit_args, denied, 16, 120000,
                    patches, digest(pnach), bridge, digest(bridge), group]], capture_output=True)
                assert result.returncode != 0 and not denied.exists()
                assert b"PC=0x00100040" in result.stderr, result
            mixed_session = root / "boot-mixed"
            mixed = json.loads(run([*jit_args, mixed_session, 16, 120000, patches,
                                    digest(pnach), bridge, digest(bridge), "BootMixed"]))
            assert mixed["projected_link"]["lowered_functions"] == 2
            assert not mixed["timed_out"]
            assert (mixed_session / "projected/admission" / owner / "accepted.txt").is_file()
            assert "EE boot patch: activated before guest execution, dispatch=0" in (
                mixed_session / "runner.log").read_text(errors="replace")
            for group, reason in (("BootShared", b"share a compiled owner"),
                                  ("BootNoChange", b"no changed boot words")):
                denied = root / ("boot-denied-" + group)
                result = subprocess.run([str(x) for x in [*jit_args, denied, 16, 120000,
                    patches, digest(pnach), bridge, digest(bridge), group]], capture_output=True)
                assert result.returncode != 0 and not denied.exists()
                assert reason in result.stderr, result
        finally:
            pnach.write_bytes(old_pnach)
        # Direct J trampoline: compare native V2 admission against the
        # existing Python certificate and independently lifted IR.
        try:
            jump = lambda pc: 0x08000000 | (pc >> 2)
            changes = {0x100040: jump(0x100080), 0x100080: 0x24020007,
                       0x100084: 0x24420002, 0x100088: jump(0x100048),
                       0x10008c: 0}
            raw = ("[Trampoline]\n" + "".join(
                f"patch=1,EE,{pc:08X},word,{word:08X}\n"
                for pc, word in changes.items())).encode("ascii")
            pnach.write_bytes(old_pnach + raw)
            injection_receipt, injection_image = project.projection_report(
                elf.read_bytes(), parse_pnach(pnach.read_bytes()), ["Trampoline"],
                normalize=True, project=True)
            reference_stage = root / "python-trampoline"
            records = stage_replacements(reference_stage, injection_image,
                injection_receipt, metadata, recomp, run, allow_injected=True,
                original=elf.read_bytes())
            assert len(records) == 1 and records[0]["entry"] == 0x100040
            assert records[0]["new_blocks"] == [0x100048, 0x100080], records
            injection_session = root / "native-trampoline"
            injected = json.loads(run([*jit_args, injection_session, 16, 120000,
                patches, digest(pnach), bridge, digest(bridge), "Trampoline"]))
            injection_stage = injection_session / "projected/admission"
            assert (injection_session / "projected/patched.elf").read_bytes() == injection_image
            assert (injection_session / "code-vsync.txt").read_bytes() == (reference_stage / "vsync.txt").read_bytes()
            assert (injection_stage / "inventory.txt").read_bytes() == (reference_stage / "inventory.txt").read_bytes()
            assert (injection_stage / owner / "plan.txt").read_bytes().split() == (
                reference_stage / owner / "plan.txt").read_bytes().split()
            assert digest(injection_stage / owner / "module.ll") == records[0]["ir_sha256"]
            assert (injection_stage / owner / "accepted.txt").read_bytes() == b"1048640\n"
            assert injected["projected_link"]["linked_functions"] == 0
            assert not injected["timed_out"] and injected["exit_code"] == jit["exit_code"]
            assert "EE patch JIT: 1 replacement owners prepared" in (
                injection_session / "runner.log").read_text(errors="replace")
            denied = root / "trampoline-overlay-denied"
            result = subprocess.run([str(x) for x in [*overlay_args, denied, 16, 120000,
                patches, digest(pnach), "Trampoline"]], capture_output=True)
            assert result.returncode != 0 and not denied.exists()
            for label, modified in (
                    ("tail", raw.replace(f"{jump(0x100048):08X}".encode(),
                                         f"{jump(0x10004c):08X}".encode())),
                    ("displaced", raw.replace(b"24020007", b"24020006")),
                    ("prefix", raw.replace(b"24420002", b"241f0002"))):
                pnach.write_bytes(old_pnach + modified)
                refused = root / ("trampoline-denied-" + label)
                result = subprocess.run([str(x) for x in [*jit_args, refused, 16, 120000,
                    patches, digest(pnach), bridge, digest(bridge), "Trampoline"]], capture_output=True)
                assert result.returncode != 0, result
                assert not (refused / "runner.log").exists()
        finally:
            pnach.write_bytes(old_pnach)
        # Single-target JAL wrapper: keep original callee AOT dispatch,
        # admit only the new root while retaining the complete lifted body.
        try:
            wrapper_raw = (b"[Wrapper]\npatch=1,EE,0010000C,word,0C040024\n"
                           b"patch=1,EE,00100090,word,24840002\n"
                           b"patch=1,EE,00100094,word,08040010\n"
                           b"patch=1,EE,00100098,word,00000000\n")
            pnach.write_bytes(old_pnach + wrapper_raw)
            wrapper_receipt, wrapper_image = project.projection_report(
                elf.read_bytes(), parse_pnach(pnach.read_bytes()), ["Wrapper"],
                normalize=True, project=True)
            wrapper_reference = root / "python-wrapper"
            wrapper_records = stage_replacements(wrapper_reference, wrapper_image,
                wrapper_receipt, metadata, recomp, run, allow_injected=True,
                original=elf.read_bytes())
            wrapper_by_entry = {r["entry"]: r for r in wrapper_records}
            assert set(wrapper_by_entry) == {0x100008, 0x100090}, wrapper_records
            assert wrapper_by_entry[0x100090]["original_owner"] == 0
            assert wrapper_by_entry[0x100090]["blocks"] == [0x100090]
            wrapper_session = root / "native-wrapper"
            wrapped = json.loads(run([*jit_args, wrapper_session, 16, 120000,
                patches, digest(pnach), bridge, digest(bridge), "Wrapper"]))
            wrapper_stage = wrapper_session / "projected/admission"
            assert (wrapper_session / "projected/patched.elf").read_bytes() == wrapper_image
            assert (wrapper_session / "code-vsync.txt").read_bytes() == (wrapper_reference / "vsync.txt").read_bytes()
            assert (wrapper_stage / "inventory.txt").read_bytes() == (wrapper_reference / "inventory.txt").read_bytes()
            for entry, record in wrapper_by_entry.items():
                name = f"owner-{entry:08x}"
                assert digest(wrapper_stage / name / "module.ll") == record["ir_sha256"]
                assert (wrapper_stage / name / "plan.txt").read_bytes().split() == (
                    wrapper_reference / name / "plan.txt").read_bytes().split()
                assert (wrapper_stage / name / "accepted.txt").read_bytes() == f"{entry}\n".encode()
            assert wrapped["projected_link"]["lowered_functions"] == 2
            assert wrapped["projected_link"]["linked_functions"] == 0
            assert not wrapped["timed_out"] and wrapped["exit_code"] == jit["exit_code"]
            assert "EE patch JIT: 2 replacement owners prepared" in (
                wrapper_session / "runner.log").read_text(errors="replace")
            for label, modified in (
                    ("changed-callee", wrapper_raw + b"patch=1,EE,00100040,word,24020009\n"),
                    ("tail", wrapper_raw.replace(b"08040010", b"08040012")),
                    ("delay", wrapper_raw.replace(b"00000000", b"24840001"))):
                pnach.write_bytes(old_pnach + modified)
                refused = root / ("wrapper-denied-" + label)
                result = subprocess.run([str(x) for x in [*jit_args, refused, 16, 120000,
                    patches, digest(pnach), bridge, digest(bridge), "Wrapper"]], capture_output=True)
                assert result.returncode != 0, result
                assert not (refused / "runner.log").exists()
        finally:
            pnach.write_bytes(old_pnach)
        # Two call sites have distinct RA bit 3 values (0x14 and 0x1c).
        # Certify the exact ANDI/forward BNE two-tail wrapper and publish
        # only its three new cave blocks, not either original callee.
        try:
            conditional_raw = (
                b"[Conditional]\npatch=1,EE,0010000C,word,0C040028\n"
                b"patch=1,EE,00100014,word,0C040028\n"
                b"patch=1,EE,001000A0,word,33E10008\n"
                b"patch=1,EE,001000A4,word,14200003\n"
                b"patch=1,EE,001000A8,word,00000000\n"
                b"patch=1,EE,001000AC,word,08040010\n"
                b"patch=1,EE,001000B0,word,00000000\n"
                b"patch=1,EE,001000B4,word,08040018\n"
                b"patch=1,EE,001000B8,word,00000000\n")
            pnach.write_bytes(old_pnach + conditional_raw)
            conditional_receipt, conditional_image = project.projection_report(
                elf.read_bytes(), parse_pnach(pnach.read_bytes()), ["Conditional"],
                normalize=True, project=True)
            conditional_reference = root / "python-conditional"
            conditional_records = stage_replacements(conditional_reference, conditional_image,
                conditional_receipt, metadata, recomp, run, allow_injected=True,
                original=elf.read_bytes())
            conditional_by_entry = {r["entry"]: r for r in conditional_records}
            assert set(conditional_by_entry) == {0x100008, 0x1000a0}, conditional_records
            assert conditional_by_entry[0x1000a0]["original_owner"] == 0
            assert conditional_by_entry[0x1000a0]["blocks"] == [0x1000a0, 0x1000ac, 0x1000b4]
            conditional_session = root / "native-conditional"
            conditional = json.loads(run([*jit_args, conditional_session, 16, 120000,
                patches, digest(pnach), bridge, digest(bridge), "Conditional"]))
            conditional_stage = conditional_session / "projected/admission"
            assert (conditional_session / "projected/patched.elf").read_bytes() == conditional_image
            assert (conditional_session / "code-vsync.txt").read_bytes() == (conditional_reference / "vsync.txt").read_bytes()
            assert (conditional_stage / "inventory.txt").read_bytes() == (conditional_reference / "inventory.txt").read_bytes()
            for entry, record in conditional_by_entry.items():
                name = f"owner-{entry:08x}"
                assert digest(conditional_stage / name / "module.ll") == record["ir_sha256"]
                assert (conditional_stage / name / "plan.txt").read_bytes().split() == (
                    conditional_reference / name / "plan.txt").read_bytes().split()
                assert (conditional_stage / name / "accepted.txt").read_bytes() == f"{entry}\n".encode()
            assert conditional["projected_link"]["lowered_functions"] == 2
            assert conditional["projected_link"]["linked_functions"] == 0
            assert not conditional["timed_out"] and conditional["exit_code"] == jit["exit_code"]
            for label, modified in (
                    ("wrong-mask", conditional_raw.replace(b"33E10008", b"33E10010")),
                    ("backward", conditional_raw.replace(b"14200003", b"1420FFFF")),
                    ("wrong-tail", conditional_raw.replace(b"08040018", b"08040010"))):
                pnach.write_bytes(old_pnach + modified)
                refused = root / ("conditional-denied-" + label)
                result = subprocess.run([str(x) for x in [*jit_args, refused, 16, 120000,
                    patches, digest(pnach), bridge, digest(bridge), "Conditional"]], capture_output=True)
                assert result.returncode != 0, result
                assert not (refused / "runner.log").exists()
        finally:
            pnach.write_bytes(old_pnach)
        # A separate trusted source fixture exercises the same manifest
        # policy as retail without changing the repository's retail table.
        # Identical tool bytes preserve the existing generation provenance.
        data_workspace, data_tools, data_manifest = prepare_fixture_tools(root, tools)
        data_manifest.write_text(json.dumps({"schema": "ps2-file-data-words-v1",
            "images": {digest(elf): {"original_words": {"0x001000E0": "0x3f800000"}}}}),
            encoding="utf-8")
        data_jit_args = list(jit_args)
        data_jit_args[data_jit_args.index(tools)] = data_tools
        data_raw = (b"[FileData]\npatch=1,EE,00100040,word,24020009\n"
                    b"patch=1,EE,001000E0,word,40000000\n")
        try:
            pnach.write_bytes(old_pnach + data_raw)
            data_projection, data_image = project.projection_report(elf.read_bytes(),
                parse_pnach(pnach.read_bytes()), ["FileData"], normalize=True, project=True)
            reference_data_stage = root / "python-file-data"
            original_workspace = patch_jit.WORKSPACE_DIR
            try:
                patch_jit.WORKSPACE_DIR = data_workspace
                data_records = stage_replacements(reference_data_stage, data_image,
                    data_projection, metadata, recomp, run, allow_injected=True,
                    original=elf.read_bytes())
            finally:
                patch_jit.WORKSPACE_DIR = original_workspace
            assert len(data_records) == 1 and data_records[0]["entry"] == 0x100040
            file_data_session = root / "native-file-data"
            file_data = json.loads(run([*data_jit_args, file_data_session, 16, 120000,
                patches, digest(pnach), bridge, digest(bridge), "FileData"]))
            file_stage = file_data_session / "projected/admission"
            assert file_data["code_patch"]["file_data_manifest_sha256"] == digest(data_manifest)
            assert file_data["code_patch"]["file_backed_data_words"] == [0x1000e0]
            assert (file_data_session / "projected/patched.elf").read_bytes() == data_image
            assert (file_data_session / "code-vsync.txt").read_bytes() == (reference_data_stage / "vsync.txt").read_bytes()
            assert (file_stage / "inventory.txt").read_bytes() == (reference_data_stage / "inventory.txt").read_bytes()
            assert digest(file_stage / owner / "module.ll") == data_records[0]["ir_sha256"]
            assert (file_stage / owner / "accepted.txt").read_bytes() == b"1048640\n"
            assert not file_data["timed_out"] and file_data["exit_code"] == jit["exit_code"]
            for label, arg_list, raw in (
                    ("unknown-image", jit_args, data_raw),
                    ("partial-mask", data_jit_args, data_raw.replace(
                        b"001000E0,word,40000000", b"001000E0,byte,00000001")),
                    ("boot", data_jit_args, data_raw.replace(b"patch=1,EE,001000E0", b"patch=0,EE,001000E0")),
                    ("data-only", data_jit_args, data_raw.replace(b"patch=1,EE,00100040,word,24020009\n", b""))):
                pnach.write_bytes(old_pnach + raw)
                refused = root / ("file-data-denied-" + label)
                result = subprocess.run([str(x) for x in [*arg_list, refused, 16, 120000,
                    patches, digest(pnach), bridge, digest(bridge), "FileData"]], capture_output=True)
                assert result.returncode != 0 and not refused.exists(), result
        finally:
            pnach.write_bytes(old_pnach)
        combined_args = list(patch_args)
        combined_args[1] = "run-active-combined"
        combined_session = root / "combined-session"
        combined = json.loads(run([*combined_args, combined_session, 16, 120000,
                                   patches, digest(pnach), "Code", "--", "RAM"]))
        assert combined["code_patch"] == code_receipt["code_patch"]
        assert combined["data_patch"] == patched_receipt["data_patch"]
        assert (combined_session / "code-vsync.txt").read_bytes() == patch_runtime.plan_bytes(projection)
        assert (combined_session / "data-vsync.txt").read_bytes() == expected_plan
        combined_log = (combined_session / "runner.log").read_text(errors="replace")
        assert "EE data patch VSync summary:" in combined_log and "EE patch VSync summary:" in combined_log
        direct_report = root / "combined-direct-report.json"
        direct_combined = subprocess.run([str(runner), str(elf), str(library),
            "--max-dispatches=16", "--loop-budget=0", "--loop-yield-resumes=0",
            "--memcard-discard-writes", "--hle-startup", "--ee-clock=reference-compat", "--kseg-ram",
            f"--patch-vsync-plan={combined_session / 'code-vsync.txt'}",
            f"--patch-vsync-library={combined['projected_link']['library']}",
            f"--patch-data-vsync-plan={combined_session / 'data-vsync.txt'}",
            f"--report={direct_report}"], cwd=root, env=env, capture_output=True, timeout=120)
        assert direct_report.is_file(), direct_combined.stderr
        assert combined["exit_code"] == direct_combined.returncode and not combined["timed_out"]
        actual = json.loads((combined_session / "runner-report.json").read_text())
        expected = json.loads(direct_report.read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual[key] == expected[key], key
        for mode, extra in (("combined-sparse", []), ("combined-jit", [bridge, digest(bridge)])):
            combined_variant_args = list(combined_args)
            combined_variant_args[1] = "run-active-" + mode
            variant_session = root / mode
            variant = json.loads(run([*combined_variant_args, variant_session, 16, 120000,
                patches, digest(pnach), *extra, "Code", "--", "RAM"]))
            assert variant["code_patch"] == combined["code_patch"]
            assert variant["data_patch"] == combined["data_patch"]
            assert (variant_session / "code-vsync.txt").read_bytes() == patch_runtime.plan_bytes(projection)
            assert (variant_session / "data-vsync.txt").read_bytes() == expected_plan
            assert variant["projected_link"]["lowered_functions"] == 1
            assert not variant["timed_out"] and variant["exit_code"] == combined["exit_code"]
            log = (variant_session / "runner.log").read_text(errors="replace")
            assert "EE data patch VSync summary:" in log and "EE patch VSync summary:" in log
            if mode == "combined-jit":
                assert variant["projected_link"]["linked_functions"] == 0
                variant_stage = variant_session / "projected/admission"
                assert (variant_stage / "inventory.txt").read_bytes() == (jit_stage / "inventory.txt").read_bytes()
                assert (variant_stage / owner / "accepted.txt").read_bytes() == b"1048640\n"
            else:
                assert batch_hashes(variant_session) == batch_hashes(combined_session)
            variant_report = json.loads((variant_session / "runner-report.json").read_text())
            for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                        "guest_instruction_attempts", "gpr_lo", "history"):
                assert variant_report[key] == actual[key], key
            for index, groups in enumerate((["Code", "--", "Code"], ["Code", "--", "Boot"],
                                            ["Code", "--"], ["RAM", "--", "Code"])):
                refused = root / f"{mode}-denied-{index}"
                result = subprocess.run([str(x) for x in [*combined_variant_args, refused, 16, 120000,
                    patches, digest(pnach), *extra, *groups]], capture_output=True)
                assert result.returncode != 0 and not refused.exists(), result
        for index, groups in enumerate((["Code", "--", "Code"], ["Code", "--", "Boot"],
                                        ["Code", "--"], ["RAM", "--", "Code"],
                                        ["Code", "RAM"])):
            bad = root / f"bad-combined-{index}"
            result = subprocess.run([str(x) for x in [*combined_args, bad, 16, 120000,
                patches, digest(pnach), *groups]], capture_output=True)
            assert result.returncode != 0 and not bad.exists()
        execute(session, ok=False)
        # Corrupt provenance history without changing the ELF or IR.
        stale = json.loads(original_provenance)
        stale["history"][stale["metadata_sha256"]]["map"] = "0" * 64
        provenance.write_text(json.dumps(stale))
        bad = root / "stale"
        result = subprocess.run([str(a) for a in [*args, bad, 2, 2]], capture_output=True)
        assert result.returncode != 0 and not bad.exists()
        provenance.write_bytes(original_provenance)
        assert meta.read_bytes() == original_meta
        assert not (work / "translation-cache.json").exists()
    print("source-bound real EE dispatch: 192/192 executions; exact cross-profile transcripts", flush=True)


def live_discovery(cli, recomp, compiler, runner, bridge):
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"
    with tempfile.TemporaryDirectory(prefix="native-live-discovery-") as temp:
        root = Path(temp).resolve()
        env = {k: v for k, v in os.environ.items()
               if not k.upper().startswith(("PS2_", "EE_WEBGPU_")) and k.upper() != "LLVM_PROFILE_FILE"}
        env["PS2_HOST_AUDIO"] = "0"
        # Real cache-miss lift, differential against the existing append path.
        caller = root / "caller.elf"
        make_call_elf(caller)
        miss_work = root / "miss-ee"
        miss_ir = miss_work / "ir"
        run([recomp, caller, miss_ir, "--function=0x00100008"])
        miss_meta = miss_ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(miss_meta, caller)
        baseline = json.loads(miss_meta.read_text(encoding="utf-8"))
        assert baseline["function_count"] == 1
        before_hashes = {fn["ir_path"]: digest(miss_ir / fn["ir_path"]) for fn in baseline["functions"]}
        shared_ee_ir.publish(miss_meta, run_game.ir_generation_inputs(caller, source, recomp), before_hashes)
        original_files = {p.name: digest(p) for p in miss_ir.iterdir() if p.is_file()}
        stage = root / "stage"
        stage_args = [cli, "stage-miss", caller, miss_meta, recomp, source, tools]
        def stage_call(path, pc, ok=True):
            result = subprocess.run([str(a) for a in [*stage_args, path, pc]],
                capture_output=True, encoding="utf-8", errors="replace", timeout=180)
            assert result.returncode == (0 if ok else 1), result
            return json.loads(result.stdout) if ok else None
        with shared_ee_ir.ir_lock(miss_work):
            stage_call(root / "blocked miss", "0x00100030", ok=False)
        for index, pc in enumerate(("0", "0x00100031", "0x00100008", "0x80000000")):
            invalid = root / f"invalid-miss-{index}"
            stage_call(invalid, pc, ok=False)
            assert not invalid.exists()
        staged = stage_call(stage, "0x00100030")
        assert staged == json.loads((stage / "staged-miss.json").read_text())
        assert staged["function_count"] == 2 and staged["pc"] == 0x00100030
        assert not staged["runtime_launch_allowed"]
        assert {p.name: digest(p) for p in miss_ir.iterdir() if p.is_file()} == original_files
        merged = json.loads((stage / "merged-metadata.json").read_text())
        assert merged["functions"][:-1] == baseline["functions"]
        assert staged["merged_map_sha256"] == shared_ee_ir.map_digest(merged)
        assert staged["new_module_sha256"] == digest(stage / staged["new_module"])
        # Python mutates only an independent clone; the native lift is staged.
        oracle = root / "oracle-ee"
        shutil.copytree(miss_work, oracle)
        oracle_meta = oracle / "ir/ee_functions.json"
        with shared_ee_ir.ir_lock(oracle):
            added = run_game.batch_append_functions(recomp, caller, oracle, oracle_meta, [0x00100030])
        assert len(added) == 1
        assert json.loads(oracle_meta.read_text()) == merged
        assert digest(added[0]) == staged["new_module_sha256"]
        miss_cache = root / "miss-cache"
        miss_cache.mkdir()
        base = miss_cache / "generation-base"
        run([cli, "prepare-generation", caller, miss_meta, recomp, source, tools, compiler, base, 2, 2])
        run([cli, "activate-generation", caller, miss_meta, recomp, source, tools, compiler,
             miss_cache, 2, base.name, digest(base / "generation.json")])
        base_hashes = {p.relative_to(base).as_posix(): digest(p) for p in base.rglob("*") if p.is_file()}
        pointer = (miss_cache / "native-active.json").read_bytes()
        stage_hash = digest(stage / "staged-miss.json")
        link_args = [cli, "link-miss", caller, miss_meta, recomp, source, tools, compiler,
                     miss_cache, 2, stage]
        replacement = root / "replacement"
        def link_miss(path, expected_hash=stage_hash, ok=True):
            result = subprocess.run([str(a) for a in [*link_args, expected_hash, path, 2]],
                capture_output=True, encoding="utf-8", errors="replace", timeout=180)
            assert result.returncode == (0 if ok else 1), result
            return json.loads(result.stdout) if ok else None
        link_miss(root / "wrong-miss", "0" * 64, ok=False)
        assert not (root / "wrong-miss").exists()
        linked = link_miss(replacement)
        assert linked == json.loads((replacement / "replacement.json").read_text())
        assert linked["ir_hashes"] == staged["ir_hashes"]
        assert linked["reused_guest_objects"] == 1
        assert linked["reused_runtime_objects"] == 7
        assert linked["library_sha256"] == digest(replacement / linked["library"])
        assert (miss_cache / "native-active.json").read_bytes() == pointer
        assert {p.relative_to(base).as_posix(): digest(p) for p in base.rglob("*") if p.is_file()} == base_hashes
        # Compare direct execution of the replacement with an independently
        # published oracle append and ordinary native full generation.
        oracle_generation = root / "oracle-generation"
        oracle_receipt = json.loads(run([cli, "prepare-generation", caller, oracle_meta, recomp,
                                         source, tools, compiler, oracle_generation, 2, 2]))
        reports = []
        for label, lib in (("replacement", replacement / linked["library"]),
                           ("oracle", oracle_generation / oracle_receipt["library"])):
            report_path = root / (label + "-report.json")
            result = subprocess.run([str(runner), str(caller), str(lib), "--max-dispatches=8",
                 "--memcard-discard-writes", f"--report={report_path}"], cwd=root, env=env,
                 capture_output=True, timeout=120)
            assert report_path.is_file(), result.stderr
            reports.append((result.returncode, json.loads(report_path.read_text())))
        assert reports[0][0] == reports[1][0]
        assert reports[0][1]["dispatches"] == reports[1][1]["dispatches"] == 3
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert reports[0][1][key] == reports[1][1][key], key
        # Real live handshake: launch only the caller, compile the callee
        # while the same runner waits, then resume without replay.
        live = root / "live session"
        live_args = [cli, "run-active-live", caller, miss_meta, recomp, source, tools,
                     compiler, miss_cache, 2, runner, digest(runner), live, 8, 120000, 1, 2]
        live_receipt = json.loads(run(live_args))
        assert live_receipt["replacement_responses"] == 1 and not live_receipt["timed_out"]
        assert live_receipt["replacement"]["pc"] == 0x00100030
        assert live_receipt["replacement"]["reused_guest_objects"] == 1
        assert live_receipt["replacement"]["reused_runtime_objects"] == 7
        assert live_receipt["report"]["dispatches"] == 3
        live_log = (live / "runner.log").read_text(errors="replace")
        assert "EE hot-expand: resumed guest pc=0x00100030" in live_log, live_log
        assert "(no replay)" in live_log and live_log.count("EE ELF entry") == 1, live_log
        actual = json.loads((live / "runner-report.json").read_text())
        assert live_receipt["exit_code"] == reports[1][0]
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual[key] == reports[1][1][key], key
        assert (miss_cache / "native-active.json").read_bytes() == pointer
        assert {p.relative_to(base).as_posix(): digest(p) for p in base.rglob("*") if p.is_file()} == base_hashes
        # Two independent callees. The second replacement must retain
        # the first callee and reuse both already-compiled guest objects.
        multi = root / "multi.elf"
        make_call_elf(multi)
        image = bytearray(multi.read_bytes())
        for offset, word in ((0x110, 0x0c04000e), (0x114, 0),
                             (0x118, 0x00000008), (0x11c, 0),
                             (0x130, 0x03e00008), (0x134, 0x24020007),
                             (0x138, 0x03e00008), (0x13c, 0x24420009)):
            struct.pack_into("<I", image, offset, word)
        multi.write_bytes(image)
        multi_work = root / "multi-ee"
        multi_ir = multi_work / "ir"
        run([recomp, multi, multi_ir, "--function=0x00100008"])
        multi_meta = multi_ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(multi_meta, multi)
        multi_map = json.loads(multi_meta.read_text())
        multi_hashes = {fn["ir_path"]: digest(multi_ir / fn["ir_path"]) for fn in multi_map["functions"]}
        shared_ee_ir.publish(multi_meta, run_game.ir_generation_inputs(multi, source, recomp), multi_hashes)
        multi_old_meta = multi_meta.read_bytes()
        multi_old_prov = (multi_ir / ".shared-ir-provenance.json").read_bytes()
        multi_original = {p.name: digest(p) for p in multi_ir.iterdir() if p.is_file()}
        multi_cache = root / "multi-cache"
        multi_cache.mkdir()
        multi_base = multi_cache / "generation-base"
        run([cli, "prepare-generation", multi, multi_meta, recomp, source, tools, compiler, multi_base, 2, 2])
        run([cli, "activate-generation", multi, multi_meta, recomp, source, tools, compiler,
             multi_cache, 2, multi_base.name, digest(multi_base / "generation.json")])
        multi_pointer = (multi_cache / "native-active.json").read_bytes()
        multi_args = [cli, "run-active-live", multi, multi_meta, recomp, source, tools, compiler,
                      multi_cache, 2, runner, digest(runner)]
        multi_live = root / "multi-live"
        multi_receipt = json.loads(run([*multi_args, multi_live, 16, 120000, 2, 2]))
        assert multi_receipt["replacement_responses"] == 2 and not multi_receipt["timed_out"]
        assert not multi_receipt["expansion_budget_reached"]
        chain = multi_receipt["replacement_chain"]
        assert [row["receipt"]["pc"] for row in chain] == [0x00100030, 0x00100038]
        assert [row["receipt"]["reused_guest_objects"] for row in chain] == [1, 2]
        assert [row["receipt"]["reused_runtime_objects"] for row in chain] == [7, 7]
        assert chain[0]["receipt"]["previous_replacement_sha256"] is None
        assert chain[1]["receipt"]["previous_replacement_sha256"] == chain[0]["sha256"]
        for row in chain:
            assert digest(multi_live / row["directory"] / "replacement.json") == row["sha256"]
        log = (multi_live / "runner.log").read_text(errors="replace")
        assert log.count("EE ELF entry") == 1 and log.count("(no replay)") == 2, log
        multi_oracle = root / "multi-oracle"
        shutil.copytree(multi_work, multi_oracle)
        multi_oracle_meta = multi_oracle / "ir/ee_functions.json"
        with shared_ee_ir.ir_lock(multi_oracle):
            for pc in (0x00100030, 0x00100038):
                assert len(run_game.batch_append_functions(recomp, multi, multi_oracle, multi_oracle_meta, [pc])) == 1
        # Direct preparation with a guest-anchored contiguous pointer
        # array: two real callees admitted by one replacement. The cap
        # counts functions, not responses, and does not admit other siblings.
        table_root = root / "direct-prefetch"
        table_disc = table_root / "disc"
        table_disc.mkdir(parents=True)
        table_elf = table_disc / "GAME.ELF"
        table_image = bytearray(multi.read_bytes())
        # make_call_elf backs only 0x40 bytes. Extend both the file and
        # PT_LOAD range to cover the new functions and the pointer array.
        table_image.extend(bytes(0x200 - len(table_image)))
        struct.pack_into("<II", table_image, 52 + 16, 0x100, 0x100)
        for offset, value in ((0x140, 0x03e00008), (0x144, 0), (0x148, 0x03e00008), (0x14c, 0),
                              (0x1c0, 0x00100030), (0x1c4, 0x00100038),
                              (0x1c8, 0x00100040), (0x1cc, 0x00100048)):
            struct.pack_into("<I", table_image, offset, value)
        table_elf.write_bytes(table_image)
        (table_disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:/GAME.ELF;1\n", encoding="ascii")
        table_game, table_identity = game_identity(table_elf)
        table_ir = table_root / "generated" / table_game / "ee/ir"
        table_runtime = table_root / "runtime" / table_game
        for folder in (table_ir.parent.parent, table_runtime):
            folder.mkdir(parents=True)
            (folder / "elf-identity.json").write_text(json.dumps(table_identity), encoding="utf-8")
        run([recomp, table_elf, table_ir, "--function=0x00100008"])
        table_meta = table_ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(table_meta, table_elf)
        table_initial = json.loads(table_meta.read_text())
        table_hashes = {fn["ir_path"]: digest(table_ir / fn["ir_path"]) for fn in table_initial["functions"]}
        shared_ee_ir.publish(table_meta, run_game.ir_generation_inputs(table_elf, source, recomp), table_hashes)
        table_oracle = table_ir.parent.parent / "oracle"
        shutil.copytree(table_ir.parent, table_oracle)
        table_oracle_meta = table_oracle / "ir/ee_functions.json"
        with shared_ee_ir.ir_lock(table_oracle):
            assert len(run_game.batch_append_functions(recomp, table_elf, table_oracle, table_oracle_meta,
                                                      [0x00100030, 0x00100038])) == 2
        table_session = table_root / "session"
        table_args = [str(table_elf), "--disc-folder=" + str(table_disc), "--functions=all",
                      "--build-dir=" + str(recomp.parent), "--emit-opt=2", "--emit-jobs=2",
                      "--auto-expand=2", "--max-dispatches=16", "--timeout-seconds=120",
                      "--memcard-discard-writes"]
        table_command = [cli, "run-direct-game", table_root, recomp, source, tools, compiler,
                         runner, digest(runner), table_session,
                         *("--direct-arg=" + arg for arg in table_args)]
        prefetch = json.loads(run(table_command))["session"]
        assert prefetch["expanded_functions"] == 2 and prefetch["replacement_responses"] == 1
        assert prefetch["publication"]["appended_functions"] == 2
        assert not prefetch["expansion_budget_reached"]
        assert prefetch["replacement_chain"][0]["receipt"]["appended_entries"] == 2
        assert json.loads(table_meta.read_text()) == json.loads(table_oracle_meta.read_text())
        for name in prefetch["publication"]["inputs"]["ir_hashes"]:
            assert digest(table_ir / name) == digest(table_oracle_meta.parent / name)
        assert (table_session / "runner.log").read_text(errors="replace").count("(no replay)") == 1
        table_command[9] = table_root / "warm"
        table_command.append("--direct-arg=--no-recompile")
        warm = json.loads(run(table_command))["session"]
        assert warm["expanded_functions"] == 0 and warm["publication"] is None
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert json.loads((table_session / "runner-report.json").read_text())[key] == json.loads(
                (table_root / "warm/runner-report.json").read_text())[key], key

        # Reconstruct the exact ordered historical inventory without
        # executing a guest or touching the existing cache.
        oracle_map = json.loads(multi_oracle_meta.read_text())
        known = [fn["ir_path"] for fn in oracle_map["functions"]]
        manifest = root / "known.json"
        archived = {"schema": "ee-translation-cache-v1",
                    "inputs": {"ELF": digest(multi)},
                    "ir_sources": run_game.ir_generation_inputs(multi, source, recomp),
                    "known_entries": known,
                    "ir_hashes": {name: digest(multi_oracle_meta.parent / name) for name in known}}
        manifest.write_text(json.dumps(archived), encoding="utf-8")
        reconstructed = root / "reconstructed"
        reconstruct = [cli, "reconstruct-known-ir", multi, recomp, source, tools,
                       manifest, digest(manifest), reconstructed, 120000]
        receipt = json.loads(run(reconstruct))
        assert receipt == json.loads((reconstructed / "reconstruction.json").read_text())
        assert receipt["known_entries"] == known and not receipt["runtime_launch_allowed"]
        assert receipt["inputs"]["ir_hashes"] == archived["ir_hashes"]
        reconstructed_meta = json.loads((reconstructed / "ir/ee_functions.json").read_text())
        assert reconstructed_meta["functions"] == oracle_map["functions"]
        assert (multi_cache / "native-active.json").read_bytes() == multi_pointer
        assert {p.name: digest(p) for p in multi_ir.iterdir() if p.is_file()} == multi_original
        bad = root / "reconstruct-bad"
        reconstruct[8] = bad
        reconstruct[7] = "0" * 64
        denied = subprocess.run([str(x) for x in reconstruct], capture_output=True)
        assert denied.returncode != 0 and not bad.exists()
        archived["ir_hashes"][known[-1]] = "0" * 64
        manifest.write_text(json.dumps(archived), encoding="utf-8")
        reconstruct[7] = digest(manifest)
        denied = subprocess.run([str(x) for x in reconstruct], capture_output=True)
        assert denied.returncode != 0 and not (bad / "reconstruction.json").exists()
        assert not (bad / "ir/.shared-ir-provenance.json").exists()
        # Historical live receipts may lack an explicit order array. The
        # serialized IR dictionary still supplies its original order.
        legacy = root / "translation-cache.json"
        legacy.write_text(json.dumps({"schema": "ee-translation-cache-v1",
            "inputs": {"ELF": digest(multi)},
            "ir_sources": run_game.ir_generation_inputs(multi, source, recomp),
            "ir_hashes": {name: digest(multi_oracle_meta.parent / name) for name in known}}),
            encoding="utf-8")
        reconstruct[6] = legacy
        reconstruct[7] = digest(legacy)
        reconstruct[8] = root / "legacy-reconstructed"
        legacy_receipt = json.loads(run(reconstruct))
        assert legacy_receipt["known_entries"] == known
        assert legacy_receipt["inputs"]["map_sha256"] == receipt["inputs"]["map_sha256"]
        unordered_history = root / "unordered-history.json"
        shutil.copyfile(legacy, unordered_history)
        reconstruct[6] = unordered_history
        reconstruct[7] = digest(unordered_history)
        reconstruct[8] = root / "unordered-history-denied"
        denied = subprocess.run([str(x) for x in reconstruct], capture_output=True)
        assert denied.returncode != 0 and not reconstruct[8].exists()
        # A verified IR-only archive (or unpacked displaced backup) can now
        # feed the same reconstruction engine. Historical receipt paths are
        # selected explicitly; never install backed-up IR or native objects.
        backup_root = root / "historical-backup"
        backup_ir = backup_root / "ir"
        backup_ir.mkdir(parents=True)
        for name in known:
            shutil.copyfile(multi_oracle_meta.parent / name, backup_ir / name)
        selected = backup_root / "O2/translation-cache.json"
        selected.parent.mkdir()
        shutil.copyfile(legacy, selected)
        backup_inventory = backup_root / "backup-inventory.json"

        def publish_backup_inventory():
            files = {p.relative_to(backup_root).as_posix(): {
                "sha256": digest(p), "size": p.stat().st_size}
                for p in backup_root.rglob("*") if p.is_file() and p != backup_inventory}
            backup_inventory.write_text(json.dumps({
                "schema": "ee-recovery-ir-backup-v1", "files": files}), encoding="utf-8")
            return digest(backup_inventory)

        backup_hash = publish_backup_inventory()
        backup_output = root / "backup-reconstructed"
        backup_command = [cli, "reconstruct-ir-backup", multi, recomp, source, tools,
                          backup_root, backup_hash, "O2/translation-cache.json",
                          backup_output, 120000]
        backup_receipt = json.loads(run(backup_command))
        assert backup_receipt == json.loads((backup_output / "backup-reconstruction.json").read_text())
        assert backup_receipt["schema"] == "ps2-native-backup-reconstruction-v1"
        assert not backup_receipt["runtime_launch_allowed"]
        assert backup_receipt["backup_inventory_sha256"] == backup_hash
        assert backup_receipt["manifest_sha256"] == digest(selected)
        assert backup_receipt["reconstruction_sha256"] == digest(backup_output / "reconstruction.json")
        assert backup_receipt["reconstruction"]["inputs"]["ir_hashes"] == receipt["inputs"]["ir_hashes"]
        assert backup_receipt["reconstruction"]["inputs"]["map_sha256"] == receipt["inputs"]["map_sha256"]
        assert digest(backup_inventory) == backup_hash
        refused_backup = root / "backup-refused"

        def refuse_backup(hash_value=backup_hash, manifest_name="O2/translation-cache.json",
                          output=refused_backup):
            command = backup_command[:7] + [hash_value, manifest_name, output, 120000]
            denied = subprocess.run([str(x) for x in command], capture_output=True)
            assert denied.returncode != 0 and not output.exists(), denied

        refuse_backup("0" * 64)
        refuse_backup(manifest_name="../translation-cache.json")
        refuse_backup(manifest_name="ir/" + known[0])
        refuse_backup(output=backup_root / "nested")
        original_manifest = selected.read_bytes()
        selected.write_bytes(original_manifest + b" ")
        refuse_backup()
        # Even with a freshly self-consistent backup inventory, source
        # identity is still checked against the actual ELF.
        wrong = json.loads(original_manifest)
        wrong["inputs"]["ELF"] = "0" * 64
        selected.write_text(json.dumps(wrong), encoding="utf-8")
        refuse_backup(publish_backup_inventory())
        selected.write_bytes(original_manifest)
        assert publish_backup_inventory() == backup_hash
        assert (multi_cache / "native-active.json").read_bytes() == multi_pointer
        assert {p.name: digest(p) for p in multi_ir.iterdir() if p.is_file()} == multi_original
        multi_full = root / "multi-full"
        full_receipt = json.loads(run([cli, "prepare-generation", multi, multi_oracle_meta, recomp,
                                       source, tools, compiler, multi_full, 2, 2]))
        full_report = root / "multi-full-report.json"
        direct_result = subprocess.run([str(runner), str(multi), str(multi_full / full_receipt["library"]),
             "--max-dispatches=16", "--memcard-discard-writes", f"--report={full_report}"], cwd=root,
             env=env, capture_output=True, timeout=120)
        assert full_report.is_file(), direct_result.stderr
        expected = json.loads(full_report.read_text())
        actual = json.loads((multi_live / "runner-report.json").read_text())
        assert multi_receipt["exit_code"] == direct_result.returncode
        assert actual["dispatches"] == expected["dispatches"] == 5
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual[key] == expected[key], key
        limited = root / "multi-limited"
        limited_receipt = json.loads(run([*multi_args, limited, 16, 120000, 1, 2]))
        assert limited_receipt["replacement_responses"] == 1 and limited_receipt["expansion_budget_reached"]
        assert (limited / "hot-expand/response-2.txt").read_bytes() == b"2\nSTOP\n"
        assert (multi_cache / "native-active.json").read_bytes() == multi_pointer
        assert {p.name: digest(p) for p in multi_ir.iterdir() if p.is_file()} == multi_original
        # Exercise the real typed multi-pass probe using a separate
        # canonical cache. Two independent callees and a cap of one
        # force a retry; the second pass must use the published first.
        probe_root = root / "multi-probe"
        probe_root.mkdir()
        probe_elf = probe_root / "multi.elf"
        shutil.copyfile(multi, probe_elf)
        (probe_root / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:/multi.elf;1\n", encoding="ascii")
        game, identity = game_identity(probe_elf)
        generated = probe_root / "generated" / game
        runtime = probe_root / "runtime" / game
        for folder in (generated, runtime):
            folder.mkdir(parents=True)
            (folder / "elf-identity.json").write_text(json.dumps(identity), encoding="utf-8")
        probe_ir = generated / "ee/ir"
        run([recomp, probe_elf, probe_ir, "--function=0x00100008"])
        probe_meta = probe_ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(probe_meta, probe_elf)
        probe_map = json.loads(probe_meta.read_text())
        original = {fn["ir_path"]: digest(probe_ir / fn["ir_path"]) for fn in probe_map["functions"]}
        shared_ee_ir.publish(probe_meta, run_game.ir_generation_inputs(probe_elf, source, recomp), original)
        settings = probe_root / "settings.json"
        config = {"runtime": {"session_mode": "Automatic", "runtime_idle_skip": "0",
                              "window": "0", "snapshot": "0",
                              "numeric_max_expansion_dispatches": "16",
                              "numeric_expansion_per_pass": "1", "numeric_expansion_passes": "2",
                              "numeric_boot_timeout_seconds": "120"}}
        settings.write_text(json.dumps(config), encoding="utf-8")
        dest = probe_root / "probe"
        command = [cli, "run-disc-session", probe_root, probe_root, recomp, source,
                   tools, compiler, 2, 2, runner, digest(runner), dest, settings, 1]
        auto = json.loads(run(command))
        assert auto["automatic_selection"] == "Quick probe"
        assert auto["preparation"]["ir_hit"] and not auto["preparation"]["generation_hit"]
        receipt = auto["session"]
        summary = json.loads((dest / "probe-summary.json").read_text())
        assert summary["pass_limit"] == 2 and summary["miss_budget_per_pass"] == 1
        assert summary["final_directory"] == "pass-2" and not summary["budget_exhausted"]
        assert len(summary["passes"]) == 2
        first = json.loads((dest / "session.json").read_text())
        second = json.loads((dest / "pass-2/session.json").read_text())
        assert first["exit_code"] == 3 and first["expansion_budget_reached"]
        assert first["publication"]["selection"] == second["selection"]
        assert second == receipt
        assert [p["appended_functions"] for p in summary["passes"]] == [1, 1]
        assert [p["retry_eligible"] for p in summary["passes"]] == [True, False]
        for row in summary["passes"]:
            assert row["receipt_sha256"] == digest(dest / row["directory"] / "session.json")
        for name, value in original.items():
            assert digest(probe_ir / name) == value
        assert len(json.loads(probe_meta.read_text())["functions"]) == 3
        command[12] = probe_root / "warm"
        warm = json.loads(run(command))["session"]
        assert warm["replacement_responses"] == 0 and warm["publication"] is None
        warm_summary = json.loads((command[12] / "probe-summary.json").read_text())
        assert len(warm_summary["passes"]) == 1 and not warm_summary["budget_exhausted"]
        a = json.loads((dest / "pass-2/runner-report.json").read_text())
        b = json.loads((command[12] / "runner-report.json").read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert a[key] == b[key], key
        # Missing canonical IR recovery uses the exact known-entry fixture,
        # not an assumption that all-function discovery matches explicit lifts.
        known = [fn["ir_path"] for fn in json.loads(probe_meta.read_text())["functions"]]
        hashes = {name: digest(probe_ir / name) for name in known}
        archived = {"schema": "ee-translation-cache-v1", "emit_opt": 2,
                    "inputs": {"ELF": digest(probe_elf)},
                    "ir_sources": run_game.ir_generation_inputs(probe_elf, source, recomp),
                    "known_entries": known, "ir_hashes": hashes}
        history = runtime / "recovery/ee-known-manifests"
        # Native preparation and append publication already archived the
        # exact inventory. No Python-generated manifest is required.
        native_manifest = second["publication"]["known_manifest"]
        historical = Path(native_manifest["path"])
        assert historical.parent == history and digest(historical) == native_manifest["sha256"]
        native_snapshot = json.loads(historical.read_text())
        assert native_snapshot["schema"] == "ps2-native-known-ir-v1"
        assert native_snapshot["known_entries"] == known and native_snapshot["ir_hashes"] == hashes
        raw = (json.dumps(archived, sort_keys=True, indent=2) + "\n").encode("utf-8")
        (history / "altered-0000000000000000.json").write_bytes(raw)
        previous_ir = probe_root / "removed-ir"
        previous_hashes = {p.name: digest(p) for p in probe_ir.iterdir() if p.is_file()}
        probe_ir.rename(previous_ir)
        settings.write_text(json.dumps({"runtime": {
            "session_mode": "Recover translation cache",
            "numeric_boot_timeout_seconds": "120"}}), encoding="utf-8")
        command[12] = probe_root / "missing-ir-recovery"
        restored = json.loads(run(command))
        assert not restored["ir_hit"] and restored["recovery"]["guest_ir_rebuilt"]
        reconstruction = restored["recovery"]["reconstruction"]
        assert reconstruction["known_entries"] == known
        assert reconstruction["manifest_sha256"] == digest(historical)
        assert Path(reconstruction["manifest"]) == historical
        assert reconstruction["inputs"]["ir_hashes"] == hashes
        prepared = json.loads(run([cli, "prepare-disc", probe_root, probe_root, recomp,
                                   source, tools, compiler, 2, 2, 120000]))
        assert prepared["selection"] == restored["selection"]
        assert {fn["ir_path"]: digest(probe_ir / fn["ir_path"])
                for fn in json.loads(probe_meta.read_text())["functions"]} == hashes
        assert previous_hashes == {p.name: digest(p) for p in previous_ir.iterdir() if p.is_file()}

        # Repair an altered module with the same authenticated map and
        # retain the complete previous directory. Simulate interruption
        # after the backup rename and resume the journal, without replay.
        # A larger but incompatible legacy recovery inventory must not
        # prevent an exact repair of the existing authenticated map.
        incompatible = dict(archived)
        extra_name = "sub_0x0010000c_0x0010000c.ll"
        incompatible["known_entries"] = [*known, extra_name]
        incompatible["ir_hashes"] = dict(hashes, **{extra_name: "0" * 64})
        legacy_profile = generated / "ee-recovery-old-O2"
        legacy_profile.mkdir()
        (legacy_profile / "translation-cache.json").write_text(json.dumps(incompatible), encoding="utf-8")
        corrupt = probe_ir / known[-1]
        corrupt.write_bytes(corrupt.read_bytes() + b"\n; damaged IR\n")
        damaged = {p.name: digest(p) for p in probe_ir.iterdir() if p.is_file()}
        command[12] = probe_root / "corrupt-ir-recovery"
        repaired = json.loads(run(command))
        assert not repaired["ir_hit"] and repaired["recovery"]["guest_ir_rebuilt"]
        details = repaired["recovery"]["reconstruction"]
        stage = Path(details["staging"])
        backup = Path(details["previous_ir"])
        assert backup == stage / "previous-ir"
        assert damaged == {p.name: digest(p) for p in backup.iterdir() if p.is_file()}
        assert {name: digest(probe_ir / name) for name in known} == hashes
        journal = probe_ir.parent / ".native-recovery-promotion.json"
        assert not journal.exists()
        assert digest(stage / "promotion.json") == details["promotion_sha256"]
        probe_ir.rename(stage / "ir")
        shutil.copyfile(stage / "promotion.json", journal)
        denied = subprocess.run([str(x) for x in [cli, "prepare-disc", probe_root, probe_root,
                                 recomp, source, tools, compiler, 2, 2, 120000]], capture_output=True)
        assert denied.returncode != 0 and journal.exists() and not probe_ir.exists()
        command[12] = probe_root / "resumed-ir-recovery"
        resumed = json.loads(run(command))
        assert resumed["recovery"]["guest_ir_rebuilt"]
        assert not journal.exists() and not (stage / "ir").exists()
        assert {name: digest(probe_ir / name) for name in known} == hashes
        assert damaged == {p.name: digest(p) for p in backup.iterdir() if p.is_file()}
        assert json.loads(run([cli, "prepare-disc", probe_root, probe_root, recomp,
                               source, tools, compiler, 2, 2, 120000]))["selection"] == resumed["selection"]
        # Opt-in persistence: both admitted misses become a shared append
        # and the final linked replacement becomes the next active generation.
        persisted = root / "multi-persisted"
        persisted_args = list(multi_args)
        persisted_args[1] = "run-active-live-persist"
        persisted_receipt = json.loads(run([*persisted_args, persisted, 16, 120000, 2, 2]))
        published = persisted_receipt["publication"]
        assert published["appended_functions"] == 2
        assert published["inputs"]["ir_hashes"] == full_receipt["inputs"]["ir_hashes"]
        assert json.loads(multi_meta.read_text()) == json.loads(multi_oracle_meta.read_text())
        current = shared_ee_ir.current_state(multi_meta, run_game.ir_generation_inputs(multi, source, recomp),
                                             published["inputs"]["ir_hashes"])
        assert current["history"][multi_original["ee_functions.json"]]["count"] == 1
        assert current["history"][digest(multi_meta)]["count"] == 3
        assert not (multi_work / ".native-append").exists()
        assert not (multi_work / "translation-cache.json").exists()
        warm_session = root / "multi-warm"
        warm = json.loads(run([*multi_args, warm_session, 16, 120000, 2, 2]))
        assert warm["replacement_responses"] == 0 and warm["publication"] is None
        warm_report = json.loads((warm_session / "runner-report.json").read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert warm_report[key] == expected[key], key
        # Reconstruct a prepared journal on a separate clone, simulating
        # interruption after one module and before metadata replacement.
        recover_work = root / "recover-ee"
        recover_ir = recover_work / "ir"
        recover_ir.mkdir(parents=True)
        recover_meta = recover_ir / "ee_functions.json"
        # The canonical ELF path is relative to metadata; both clones have
        # identical directory depth and share the original ELF.
        for fn in multi_map["functions"]:
            name = fn["ir_path"]
            shutil.copyfile(multi_ir / name, recover_ir / name)
        journal = recover_work / ".native-append"
        (journal / "modules").mkdir(parents=True)
        # Original bytes are available in the first independent session
        # provenance only through the baseline clone captured before append.
        # Use exactly the original Python metadata bytes saved below.
        (journal / "old-metadata.json").write_bytes(multi_old_meta)
        (journal / "old-provenance.json").write_bytes(multi_old_prov)
        recover_meta.write_bytes(multi_old_meta)
        (recover_ir / ".shared-ir-provenance.json").write_bytes(multi_old_prov)
        shutil.copyfile(multi_meta, journal / "new-metadata.json")
        shutil.copyfile(multi_ir / ".shared-ir-provenance.json", journal / "new-provenance.json")
        appended = [name for name in published["inputs"]["ir_hashes"] if name not in multi_hashes]
        for name in appended:
            shutil.copyfile(multi_ir / name, journal / "modules" / name)
        shutil.copyfile(multi_ir / appended[0], recover_ir / appended[0])
        journal_plan = {"schema": "ps2-native-append-journal-v1", "complete": True,
                        "metadata": recover_meta.as_posix(),
                        "guest_sources": published["inputs"]["guest_sources"],
                        "host_sources": published["inputs"]["host_sources"]}
        for label in ("old", "new"):
            for kind in ("metadata", "provenance"):
                journal_plan[f"{label}_{kind}_sha256"] = digest(journal / f"{label}-{kind}.json")
        journal_marker = journal / "journal.json"
        journal_marker.write_text(json.dumps(journal_plan))
        recover_args = [cli, "recover-append", multi, recover_meta, recomp, source, tools]
        wrong = subprocess.run([str(x) for x in [*recover_args, "0" * 64]], capture_output=True)
        assert wrong.returncode != 0 and journal_marker.is_file()
        recovered = json.loads(run([*recover_args, digest(journal_marker)]))
        assert recovered["appended_functions"] == 2
        assert recovered["inputs"]["ir_hashes"] == published["inputs"]["ir_hashes"]
        assert not journal.exists()
        link_miss(replacement, ok=False)
        stage_call(stage, "0x00100030", ok=False)
        assert {p.name: digest(p) for p in miss_ir.iterdir() if p.is_file()} == original_files
    print("native cache-miss staging: exact Python append parity; baseline unchanged", flush=True)


def paired_table(cli, recomp, compiler, runner, bridge):
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"
    with tempfile.TemporaryDirectory(prefix="native-paired-table-") as temp:
        root = Path(temp).resolve()
        # Paired guarded JR table: use the existing reference's synthetic
        # layout in a separate authenticated native generation.
        table_root = root / "paired-table"
        table_root.mkdir()
        table_elf = table_root / "original.elf"
        make_vsync_elf(table_elf, 1)
        table_image = bytearray(table_elf.read_bytes())
        table_image.extend(bytes(0x1d0 - len(table_image)))
        struct.pack_into("<I", table_image, 52 + 16, 0xd0)
        fixture = {
            8: 0x0c040010, 12: 0x24020000, 36: 0x0c040010, 40: 0x24020000,
            44: 0x0c040010, 48: 0x24020001, 52: 0x02001021, 56: 8, 60: 0,
            64: 0x2c410002, 68: 0x10200008, 72: 0,
            76: 0x3c030010, 80: 0x00021080, 84: 0x246300c0,
            88: 0x00431021, 92: 0x8c420000, 96: 0x00400008, 100: 0,
            104: 0x26100008, 108: 0x03e00008, 112: 0,
            128: 0x26100001, 132: 0x03e00008, 136: 0,
            144: 0x26100004, 148: 0x03e00008, 152: 0,
            192: 0x00100080, 196: 0x00100090,
        }
        for offset, word in fixture.items():
            struct.pack_into("<I", table_image, 0x100 + offset, word)
        table_elf.write_bytes(table_image)
        table_ir = table_root / "ee/ir"
        run([recomp, table_elf, table_ir])
        table_meta = table_ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(table_meta, table_elf)
        table_metadata = json.loads(table_meta.read_text(encoding="utf-8"))
        table_hashes = {fn["ir_path"]: digest(table_ir / fn["ir_path"]) for fn in table_metadata["functions"]}
        shared_ee_ir.publish(table_meta, run_game.ir_generation_inputs(table_elf, source, recomp), table_hashes)
        table_cache = table_root / "cache"
        table_cache.mkdir()
        table_generation = table_cache / "generation-base"
        run([cli, "prepare-generation", table_elf, table_meta, recomp, source, tools, compiler,
             table_generation, 0, 2])
        run([cli, "activate-generation", table_elf, table_meta, recomp, source, tools, compiler,
             table_cache, 0, table_generation.name, digest(table_generation / "generation.json")])
        table_patches = table_root / "patches"
        table_patches.mkdir()
        _, table_identity = game_identity(table_elf)
        table_pnach = table_patches / (table_identity["crc"] + ".pnach")
        table_raw = b"[switch]\npatch=1,EE,20100080,extended,26100002\n"
        table_pnach.write_bytes(table_raw)
        table_projection, table_projected = project.projection_report(table_image,
            parse_pnach(table_raw), ["switch"], normalize=True, project=True)
        reference_table = table_root / "python-table"
        table_records = stage_replacements(reference_table, table_projected, table_projection,
            table_metadata, recomp, run, original=bytes(table_image), allow_jump_tables=True)
        assert [r["entry"] for r in table_records] == [0x100080, 0x100090]
        table_args = [cli, "run-active-jit", table_elf, table_meta, recomp, source, tools,
                      compiler, table_cache, 0, runner, digest(runner)]
        table_session = table_root / "native-table"
        table_receipt = json.loads(run([*table_args, table_session, 128, 120000,
            table_patches, digest(table_pnach), bridge, digest(bridge), "switch"]))
        table_stage = table_session / "projected/admission"
        assert table_receipt["projected_link"]["linked_functions"] == 0
        assert table_receipt["projected_link"]["lowered_functions"] == 2
        assert not table_receipt["timed_out"] and table_receipt["exit_code"] not in (1, 2)
        assert (table_stage / "inventory.txt").read_bytes() == (reference_table / "inventory.txt").read_bytes()
        assert (table_session / "code-vsync.txt").read_bytes() == (reference_table / "vsync.txt").read_bytes()
        for record in table_records:
            for prefix, arm in (("owner", record), ("original", record["original_pair"])):
                name = f"{prefix}-{record['entry']:08x}"
                assert digest(table_stage / name / "module.ll") == arm["ir_sha256"]
                assert (table_stage / name / "plan.txt").read_bytes().split() == (
                    reference_table / name / "plan.txt").read_bytes().split()
                assert (table_stage / name / "accepted.txt").read_bytes() == f"{record['entry']}\n".encode()
        # The same certificate can link both sparse AOT arms. Compare
        # their plans and bounded execution against the ORC session.
        paired_overlay_args = list(table_args)
        paired_overlay_args[1] = "run-active-overlay"
        paired_overlay_session = table_root / "native-paired-overlay"
        paired_overlay = json.loads(run([*paired_overlay_args, paired_overlay_session, 128, 120000,
            table_patches, digest(table_pnach), "switch"]))
        paired_link = paired_overlay["projected_link"]
        paired_admission = paired_link["admission"]
        paired_stage = paired_overlay_session / "projected/admission"
        assert paired_link["linked_functions"] == 2
        assert table_receipt["raw_lift_cache"] == {"hits": 0, "misses": 4}
        assert paired_overlay["raw_lift_cache"] == {"hits": 4, "misses": 0}
        assert not list((paired_overlay_session / "projected/paired").glob("*.log"))
        assert paired_admission["original_linked_functions"] == 2
        assert digest(Path(paired_admission["original_library"])) == paired_admission["original_library_sha256"]
        assert digest(Path(paired_admission["library"])) == paired_link["library_sha256"]
        assert (paired_stage / "inventory.txt").read_bytes() == (table_stage / "inventory.txt").read_bytes()
        assert (paired_overlay_session / "code-vsync.txt").read_bytes() == (table_session / "code-vsync.txt").read_bytes()
        for record in table_records:
            for prefix in ("owner", "original"):
                name = f"{prefix}-{record['entry']:08x}"
                assert (paired_stage / name / "plan.txt").read_bytes() == (table_stage / name / "plan.txt").read_bytes()
                assert (paired_stage / name / "accepted.txt").read_bytes() == f"{record['entry']}\n".encode()
        assert not paired_overlay["timed_out"] and paired_overlay["exit_code"] == table_receipt["exit_code"]
        pair_jit_report = json.loads((table_session / "runner-report.json").read_text())
        pair_overlay_report = json.loads((paired_overlay_session / "runner-report.json").read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert pair_overlay_report[key] == pair_jit_report[key], key
        pair_warm_session = table_root / "native-paired-overlay-warm"
        pair_warm = json.loads(run([*paired_overlay_args, pair_warm_session, 128, 120000,
            table_patches, digest(table_pnach), "switch"]))
        assert not paired_overlay["patch_stage_cache"]["hit"]
        assert pair_warm["patch_stage_cache"] == {"key": paired_overlay["patch_stage_cache"]["key"], "hit": True}
        assert pair_warm["raw_lift_cache"] == {"hits": 0, "misses": 0}
        assert not (pair_warm_session / "projected/paired").exists()
        warm_admission = pair_warm["projected_link"]["admission"]
        for name in ("library", "original_library"):
            assert Path(warm_admission[name]).parent == pair_warm_session / "projected/native-overlay"
            assert digest(Path(warm_admission[name])) == digest(Path(paired_admission[name]))
        for record in table_records:
            for prefix in ("owner", "original"):
                name = f"{prefix}-{record['entry']:08x}"
                assert (pair_warm_session / "projected/admission" / name / "accepted.txt").read_bytes() == f"{record['entry']}\n".encode()
        pair_warm_report = json.loads((pair_warm_session / "runner-report.json").read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert pair_warm_report[key] == pair_overlay_report[key], key
        # A changed slot cannot be treated as discovery evidence; the
        # original/projected table identity must be exactly the same.
        for label, raw in (
                ("slot", table_raw + b"patch=1,EE,201000C0,extended,00100090\n"),
                ("cfg", table_raw.replace(b"26100002", b"08040024"))):
            table_pnach.write_bytes(raw)
            refused = table_root / ("denied-" + label)
            result = subprocess.run([str(x) for x in [*table_args, refused, 128, 120000,
                table_patches, digest(table_pnach), bridge, digest(bridge), "switch"]], capture_output=True)
            assert result.returncode != 0, result
            assert not (refused / "runner.log").exists()
        table_pnach.write_bytes(table_raw)


def structural_rewrite(cli, recomp, compiler, runner, bridge):
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"
    with tempfile.TemporaryDirectory(prefix="native-structural-rewrite-") as temp:
        root = Path(temp).resolve()
        data_workspace, data_tools, data_manifest = prepare_fixture_tools(root, tools)
        # Manifest-bound structural split with a borrowed trampoline.
        # Use an independent source fixture; do not add synthetic entries
        # to the retail certificate inventory.
        import ee_patch_structure
        structure_root = root / "structural"
        structure_root.mkdir()
        structure_elf = structure_root / "original.elf"
        make_elf(structure_elf)
        structure_image = bytearray(structure_elf.read_bytes())
        structure_words = {
            8: 0x03e08021, 12: 0x0c040010, 16: 0,
            20: 0x0c04001c, 24: 0, 28: 0x0200f821, 32: 0x03e00008, 36: 0,
            64: 0x24020007, 68: 0x24420001, 72: 0x24420001, 76: 0x24420001,
            80: 0x24420001, 84: 0x24420001, 88: 0x03e00008, 92: 0,
            112: 0x24420001, 116: 0, 120: 0x03e00008, 124: 0,
        }
        for offset, word in structure_words.items():
            struct.pack_into("<I", structure_image, 0x100 + offset, word)
        structure_elf.write_bytes(structure_image)
        structure_ir = structure_root / "ee/ir"
        run([recomp, structure_elf, structure_ir])
        structure_meta = structure_ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(structure_meta, structure_elf)
        structure_metadata = json.loads(structure_meta.read_text(encoding="utf-8"))
        structure_hashes = {fn["ir_path"]: digest(structure_ir / fn["ir_path"])
                            for fn in structure_metadata["functions"]}
        shared_ee_ir.publish(structure_meta, run_game.ir_generation_inputs(structure_elf, source, recomp),
                             structure_hashes)
        structure_cache = structure_root / "cache"
        structure_cache.mkdir()
        structure_generation = structure_cache / "generation-base"
        run([cli, "prepare-generation", structure_elf, structure_meta, recomp, source, tools, compiler,
             structure_generation, 0, 2])
        run([cli, "activate-generation", structure_elf, structure_meta, recomp, source, tools, compiler,
             structure_cache, 0, structure_generation.name, digest(structure_generation / "generation.json")])
        structure_patches = structure_root / "patches"
        structure_patches.mkdir()
        _, structure_identity = game_identity(structure_elf)
        structure_pnach = structure_patches / (structure_identity["crc"] + ".pnach")
        structure_changes = {0x100040: 0x03e00008, 0x100044: 0x24020007,
                             0x100048: 0x03e00008, 0x10004c: 0x24420002,
                             0x100050: 0x24420001, 0x100054: 0x0804001e,
                             0x100058: 0, 0x10005c: 0, 0x100070: 0x08040014}
        structure_raw = ("[split]\n" + "".join(
            f"patch=1,EE,{pc:08X},word,{word:08X}\n" for pc, word in sorted(structure_changes.items())
        )).encode("ascii")
        structure_pnach.write_bytes(structure_raw)
        structure_projection, structure_projected = project.projection_report(
            bytes(structure_image), parse_pnach(structure_raw), ["split"], normalize=True, project=True)
        structure_manifest = data_manifest.parent / "ps2_patch_structural_rewrites.json"
        retail_manifest = structure_manifest.read_bytes()
        manifest = {"schema": "ps2-structural-rewrites-v1", "images": {digest(structure_elf): [{
            "owner": "0x00100040", "helper": "0x00100048", "tail": "0x00100050",
            "tail_end": "0x0010005c", "end": "0x00100060", "hook_owner": "0x00100070",
            "hook_pc": "0x00100070", "hook_old_word": "0x24420001",
            "original_blocks": ["0x00100040"],
            "original_sha256": hashlib.sha256(structure_image[0x140:0x160]).hexdigest(),
            "variants": {hashlib.sha256(structure_projected[0x140:0x160]).hexdigest(): {
                "hook_word": "0x08040014", "borrow_tail": True}}
        }]}}
        structure_manifest.write_text(json.dumps(manifest), encoding="utf-8")
        structure_reference = structure_root / "python-structure"
        old_workspace = ee_patch_structure.WORKSPACE_DIR
        try:
            ee_patch_structure.WORKSPACE_DIR = data_workspace
            structure_records = stage_replacements(structure_reference, structure_projected,
                structure_projection, structure_metadata, recomp, run, original=bytes(structure_image),
                allow_injected=True)
        finally:
            ee_patch_structure.WORKSPACE_DIR = old_workspace
        assert [r["entry"] for r in structure_records] == [0x100040, 0x100048, 0x100070]
        structure_args = [cli, "run-active-jit", structure_elf, structure_meta, recomp, source, data_tools,
                          compiler, structure_cache, 0, runner, digest(runner)]
        structure_session = structure_root / "native-structure"
        structural = json.loads(run([*structure_args, structure_session, 16, 120000,
            structure_patches, digest(structure_pnach), bridge, digest(bridge), "split"]))
        structural_stage = structure_session / "projected/admission"
        assert structural["code_patch"]["structural_manifest_sha256"] == digest(structure_manifest)
        assert structural["projected_link"]["lowered_functions"] == 3
        assert structural["projected_link"]["linked_functions"] == 0
        assert not structural["timed_out"] and structural["exit_code"] not in (1, 2)
        assert (structural_stage / "inventory.txt").read_bytes() == (structure_reference / "inventory.txt").read_bytes()
        assert (structure_session / "code-vsync.txt").read_bytes() == (structure_reference / "vsync.txt").read_bytes()
        for record in structure_records:
            name = f"owner-{record['entry']:08x}"
            assert digest(structural_stage / name / "module.ll") == record["ir_sha256"]
            assert (structural_stage / name / "plan.txt").read_bytes().split() == (
                structure_reference / name / "plan.txt").read_bytes().split()
            assert (structural_stage / name / "accepted.txt").read_bytes() == f"{record['entry']}\n".encode()
        for label, raw in (("unknown-variant", structure_raw.replace(b"24420002", b"24420003")),
                           ("wrong-hook", structure_raw.replace(b"08040014", b"08040015")),
                           ("partial-mask", structure_raw.replace(b"0010005C,word,00000000",
                                                                  b"0010005C,byte,00000000"))):
            structure_pnach.write_bytes(raw)
            refused = structure_root / ("denied-" + label)
            result = subprocess.run([str(x) for x in [*structure_args, refused, 16, 120000,
                structure_patches, digest(structure_pnach), bridge, digest(bridge), "split"]], capture_output=True)
            assert result.returncode != 0 and not refused.exists(), result
        structure_manifest.write_bytes(retail_manifest)


def patched_discovery(cli, recomp, compiler, runner, bridge):
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"
    with tempfile.TemporaryDirectory(prefix="native-patched-discovery-") as temp:
        root = Path(temp).resolve()
        # Ordinary misses during a patched ORC session use the original
        # ELF and publish only acknowledged evidence, never a new AOT map.
        from ee_jit_discovery import DiscoveryJournal
        from ee_live_jit import stage_miss
        discovery_root = root / "patched-discovery"
        discovery_root.mkdir()
        discovery_elf = discovery_root / "original.elf"
        make_call_elf(discovery_elf)
        discovery_image = bytearray(discovery_elf.read_bytes())
        struct.pack_into("<I", discovery_image, 0x10c, 0x24840001)
        discovery_elf.write_bytes(discovery_image)
        game, identity = game_identity(discovery_elf)
        (discovery_root / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\\\original.elf;1\n", encoding="ascii")
        generated = discovery_root / "generated" / game
        runtime = discovery_root / "runtime" / game
        for folder in (generated, runtime):
            folder.mkdir(parents=True)
            (folder / "elf-identity.json").write_text(json.dumps(identity), encoding="utf-8")
        discovery_ir = generated / "ee/ir"
        run([recomp, discovery_elf, discovery_ir, "--function=0x00100008"])
        discovery_meta = discovery_ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(discovery_meta, discovery_elf)
        discovery_metadata = json.loads(discovery_meta.read_text(encoding="utf-8"))
        discovery_sources = run_game.ir_generation_inputs(discovery_elf, source, recomp)
        discovery_hashes = {fn["ir_path"]: digest(discovery_ir / fn["ir_path"])
                            for fn in discovery_metadata["functions"]}
        shared_ee_ir.publish(discovery_meta, discovery_sources, discovery_hashes)
        discovery_baseline = {p.name: digest(p) for p in discovery_ir.iterdir() if p.is_file()}
        discovery_cache = generated / "ee/native-sdk/profile-0"
        discovery_cache.mkdir(parents=True)
        discovery_generation = discovery_cache / "generation-base"
        run([cli, "prepare-generation", discovery_elf, discovery_meta, recomp, source, tools, compiler,
             discovery_generation, 0, 2])
        run([cli, "activate-generation", discovery_elf, discovery_meta, recomp, source, tools, compiler,
             discovery_cache, 0, discovery_generation.name, digest(discovery_generation / "generation.json")])
        discovery_pointer = (discovery_cache / "native-active.json").read_bytes()
        discovery_patches = discovery_root / "patches"
        discovery_patches.mkdir()
        _, discovery_identity = game_identity(discovery_elf)
        discovery_pnach = discovery_patches / (discovery_identity["crc"] + ".pnach")
        discovery_pnach.write_bytes(b"[Code]\npatch=1,EE,0010000C,word,24840002\n")
        discovery_args = [cli, "run-active-jit-discover", discovery_elf, discovery_meta,
                          recomp, source, tools, compiler, discovery_cache, 0, runner, digest(runner)]
        reference_journal = DiscoveryJournal(discovery_root / "python-journal.json", discovery_elf, discovery_sources)
        reference_miss = stage_miss(discovery_root / "python-miss", 0x100030, recomp,
            discovery_elf, discovery_meta, {0x100008}, reference_journal, run, shared_ee_ir.module_path)
        reference_journal.record(reference_miss["entry"], reference_miss["words"], reference_miss["ir_sha256"])
        for index in range(2):
            discovery_session = discovery_root / f"session-{index}"
            discovery = json.loads(run([*discovery_args, discovery_session, 16, 120000,
                discovery_patches, digest(discovery_pnach), bridge, digest(bridge), 1, "Code"]))
            assert discovery["patch_stage_cache"]["hit"] == (index == 1)
            assert discovery["ordinary_lift_cache"] == {"hits": index, "misses": 1 - index}
            assert isinstance(discovery["closing_generation_validation_ms"], int)
            assert discovery["closing_generation_validation_ms"] >= 0
            assert (discovery_session / "hot-expand/jit-1/lift").is_dir() == (index == 0)
            assert discovery["replacement_responses"] == 0 and not discovery["timed_out"]
            assert discovery["exit_code"] not in (1, 2)
            assert len(discovery["ordinary_discovery_admissions"]) == 1
            admission = discovery["ordinary_discovery_admissions"][0]
            assert admission["record"]["entry"] == 0x100030
            assert admission["record"]["ir_sha256"] == reference_miss["ir_sha256"]
            assert admission["blocks"] == reference_miss["blocks"]
            assert (discovery_cache / "jit-discovery.json").read_bytes() == reference_journal.path.read_bytes()
            assert discovery["ordinary_discovery_journal"] == json.loads(reference_journal.path.read_bytes())
            assert (discovery_session / "hot-expand/jit-1/accepted.txt").read_bytes() == b"1048624\n"
            assert discovery["report"] is not None
        # Native unpatched Full replay uses the same ordinary miss
        # protocol, without any patch reservation or projected library.
        settings = discovery_root / "orc-settings.json"
        config = {"orc_bridge": str(bridge), "orc_bridge_sha256": digest(bridge),
                  "runtime": {"unpatched_orc": "1", "window": "0", "snapshot": "0",
                              "runtime_idle_skip": "0", "numeric_max_replay_dispatches": "16",
                              "numeric_boot_timeout_seconds": "120"}}
        settings.write_text(json.dumps(config), encoding="utf-8")
        unpatched_reports = []
        for index in range(2):
            dest = discovery_root / f"orc-{index}"
            command = [cli, "run-disc-session", discovery_root, discovery_root, recomp,
                       source, tools, compiler, 0, 2, runner, digest(runner), dest, settings, 1]
            result = json.loads(run(command))
            assert result["preparation"]["generation_hit"]
            session = result["session"]
            assert session["exit_code"] not in (1, 2) and not session["timed_out"]
            assert session["code_patch"] is None and session["projected_link"] is None
            assert session["ordinary_lift_cache"] == {"hits": 1, "misses": 0}
            assert isinstance(session["closing_generation_validation_ms"], int)
            assert session["closing_generation_validation_ms"] >= 0
            assert not (dest / "hot-expand/jit-1/lift").exists()
            assert session["replacement_responses"] == 0
            assert len(session["ordinary_discovery_admissions"]) == 1
            assert session["ordinary_discovery_admissions"][0]["record"] == discovery["ordinary_discovery_admissions"][0]["record"]
            assert session["orc_bridge_sha256"] == digest(bridge)
            guards = session["ordinary_discovery_artifact_guards"]
            assert guards["guarded"] + guards["full_hash"] == 5
            if sys.platform != "win32":
                assert guards["guarded"] == 0
            assert (dest / "hot-expand/jit-1/accepted.txt").read_bytes() == b"1048624\n"
            assert (discovery_cache / "jit-discovery.json").read_bytes() == reference_journal.path.read_bytes()
            unpatched_reports.append(json.loads((dest / "runner-report.json").read_text()))
        for field in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                      "guest_instruction_attempts", "gpr_lo", "history"):
            assert unpatched_reports[0][field] == unpatched_reports[1][field], field
        # A retained lift is subordinate to the acknowledged journal digest.
        # Even same-length corruption with restored mtime must be refused.
        retained, = (discovery_cache / "jit-lifts").glob("*/module.ll")
        raw = retained.read_bytes()
        stamp = retained.stat()
        retained.write_bytes(bytes([raw[0] ^ 1]) + raw[1:])
        os.utime(retained, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
        command[12] = discovery_root / "orc-corrupt-lift"
        denied = subprocess.run([str(x) for x in command], capture_output=True)
        assert denied.returncode != 0, denied
        assert not (command[12] / "hot-expand/jit-1/accepted.txt").exists()
        assert not (command[12] / "session.json").exists()
        assert (discovery_cache / "jit-discovery.json").read_bytes() == reference_journal.path.read_bytes()
        retained.write_bytes(raw)
        command[12] = discovery_root / "orc-denied"
        for bad, budget in ((dict(config, orc_bridge_sha256="0" * 64), 1),
                            (dict(config, orc_bridge=""), 1), (config, 0)):
            settings.write_text(json.dumps(bad), encoding="utf-8")
            command[14] = budget
            denied = subprocess.run([str(x) for x in command], capture_output=True)
            assert denied.returncode != 0 and not (command[12] / "runner.log").exists(), denied
        assert discovery_pointer == (discovery_cache / "native-active.json").read_bytes()
        assert discovery_baseline == {p.name: digest(p) for p in discovery_ir.iterdir() if p.is_file()}

        # Exercise the actual P40 + ORC combination at automatic SDK
        # profile 5 without requiring a display on hosted runners.
        p40_config = dict(config, p40={"headless": True, "max_dispatches": 16, "vu1_aot": "off"},
                          discard_card_writes=True)
        settings.write_text(json.dumps(p40_config), encoding="utf-8")
        p40_cache = generated / "ee/native-sdk/profile-5"
        p40_reports = []
        incremental_env = dict(os.environ, PS2_CPP23_INCREMENTAL_VALIDATION="1")
        probe = json.loads(run([cli, "probe-ntfs", retained]))
        assert probe["schema"] == "ps2-ntfs-probe-v1"
        assert probe["sha256"] == digest(retained)
        assert probe["size"] == retained.stat().st_size
        assert not probe["warm_reused"] or probe["checkpoint_available"]
        if sys.platform != "win32":
            assert not probe["checkpoint_available"] and not probe["warm_reused"]
        print("NTFS read-only diagnostic:", probe, flush=True)
        # In-memory bulk probe must leave the selected directory unchanged.
        inventory_before = sorted(p.name for p in retained.parent.iterdir())
        bulk = json.loads(run([cli, "probe-ntfs-inventory", retained.parent]))
        assert bulk["schema"] == "ps2-ntfs-inventory-probe-v1"
        assert bulk["files"] >= 1 and bulk["bytes"] >= retained.stat().st_size
        assert bulk["cold"]["hashed"] == bulk["files"] and bulk["cold"]["reused"] == 0
        assert bulk["warm"]["reused"] + bulk["warm"]["hashed"] == bulk["files"]
        assert bulk["warm"]["reused"] <= bulk["warm"]["checkpointed"]
        assert sorted(p.name for p in retained.parent.iterdir()) == inventory_before
        if sys.platform != "win32":
            assert bulk["warm"]["reused"] == 0 and bulk["warm"]["checkpointed"] == 0
        print("NTFS inventory diagnostic:", bulk, flush=True)
        assert bulk["minimum_checkpoint_bytes"] == 0
        assert bulk["candidate_files"] == bulk["files"] and bulk["candidate_bytes"] == bulk["bytes"]
        # Bypass checkpoint acquisition for all fixture files, but still
        # verify every digest through the same parallel worker routine.
        selective = json.loads(run([cli, "probe-ntfs-inventory", retained.parent, str(bulk["bytes"] + 1)]))
        assert selective["files"] == bulk["files"] and selective["bytes"] == bulk["bytes"]
        assert selective["candidate_files"] == 0 and selective["candidate_bytes"] == 0
        for arm in ("cold", "warm"):
            assert selective[arm] == {"hashed": bulk["files"], "reused": 0, "checkpointed": 0}
        assert sorted(p.name for p in retained.parent.iterdir()) == inventory_before
        for index in range(2):
            dest = discovery_root / f"p40-orc-{index}"
            command_p40 = [cli, "run-disc-session", discovery_root, discovery_root,
                recomp, source, tools, compiler, "auto", 2, runner, digest(runner), dest, settings, 1]
            checked = subprocess.run([str(x) for x in command_p40], env=incremental_env,
                capture_output=True, encoding="utf-8", errors="replace", timeout=300)
            assert checked.returncode == 0, checked
            result = json.loads(checked.stdout)
            session = result["session"]
            assert Path(result["preparation"]["cache"]) == p40_cache
            assert result["preparation"]["generation_hit"] == (index == 1)
            assert session["max_dispatches"] == 16 and not session["timed_out"], session
            assert session["ordinary_lift_cache"] == {"hits": index, "misses": 1 - index}
            assert isinstance(session["closing_generation_validation_ms"], int)
            assert session["closing_generation_validation_ms"] >= 0
            assert "PS2_CPP23_INCREMENTAL_VALIDATION" not in session["runner_environment"]
            if sys.platform != "win32":
                assert not list(p40_cache.glob(".ntfs-proof-*.bin"))
            # Preserve the real runner error in CI instead of discarding it
            # when TemporaryDirectory unwinds on a failed admission.
            assert session["report"] is not None and session["exit_code"] not in (1, 2), (
                session["exit_code"], (dest / "runner.log").read_text(encoding="utf-8", errors="replace"))
            assert session["replacement_responses"] == 0 and session["publication"] is None
            assert session["runner_environment"]["PS2_GS_ASYNC"] == "0"
            assert session["runner_environment"]["PS2_GS_GPU_VRAM"] == "0"
            assert len(session["ordinary_discovery_admissions"]) == 1
            assert session["ordinary_discovery_admissions"][0]["record"] == discovery["ordinary_discovery_admissions"][0]["record"]
            assert (dest / "hot-expand/jit-1/accepted.txt").read_bytes() == b"1048624\n"
            assert not any(x.startswith("--gs-") for x in session["runner_arguments"])
            assert (p40_cache / "jit-discovery.json").is_file()
            p40_reports.append(json.loads((dest / "runner-report.json").read_text()))
        for field in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                      "guest_instruction_attempts", "gpr_lo", "history"):
            assert p40_reports[0][field] == p40_reports[1][field], field
        assert discovery_pointer == (discovery_cache / "native-active.json").read_bytes()
        assert discovery_baseline == {p.name: digest(p) for p in discovery_ir.iterdir() if p.is_file()}

        # A bounded native Quick probe uses the same original AOT cache,
        # but publishes only authenticated, successfully resumed additions.
        probe_card = discovery_root / "probe.raw"
        probe_card.write_bytes(bytes(8650752))
        probe_hash = digest(probe_card)
        probe_config = {"memcard": str(probe_card),
                        "runtime": {"session_mode": "Quick probe", "runtime_idle_skip": "0",
                                    "numeric_max_expansion_dispatches": "16",
                                    "numeric_max_replay_dispatches": "1",
                                    "numeric_expansion_per_pass": "1",
                                    "numeric_boot_timeout_seconds": "120"}}
        settings.write_text(json.dumps(probe_config), encoding="utf-8")
        command[14] = 2
        for index in range(2):
            dest = discovery_root / f"quick-probe-{index}"
            command[12] = dest
            result = json.loads(run(command))
            assert result["preparation"]["generation_hit"]
            session = result["session"]
            assert session["report"] is not None and not session["timed_out"]
            assert session["exit_code"] not in (1, 2)
            assert session["miss_budget"] == 1 and session["max_dispatches"] == 16
            assert session["replay_plan"]["quick_probe"]
            assert "--trace" not in session["runner_arguments"]
            assert "--memcard-discard-writes" in session["runner_arguments"]
            assert not any(x.startswith("--gs-") for x in session["runner_arguments"])
            assert session["replacement_responses"] == (1 if index == 0 else 0)
            if index == 0:
                assert session["publication"]["appended_functions"] == 1
                assert (discovery_cache / "native-active.json").read_bytes() != discovery_pointer
                probe_report = json.loads((dest / "runner-report.json").read_text())
            else:
                assert session["publication"] is None
                warm_report = json.loads((dest / "runner-report.json").read_text())
                for field in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                              "guest_instruction_attempts", "gpr_lo", "history"):
                    assert probe_report[field] == warm_report[field], field
            assert digest(probe_card) == probe_hash
            for name, original_hash in discovery_hashes.items():
                assert digest(discovery_ir / name) == original_hash


def live_groups(cli, recomp, compiler, runner, bridge):
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"
    with tempfile.TemporaryDirectory(prefix="native-live-groups-") as temp:
        root = Path(temp).resolve()
        elf = root / "original.elf"
        make_vsync_elf(elf, 1, poll=True)
        image = bytearray(elf.read_bytes())
        image[0x100:] = bytes(0x70)
        struct.pack_into("<I", image, 52 + 16, 0x70)
        # Existing VBlank reference: two callee observations and a
        # legitimate guest RAM store between paused/resumed writes.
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
        elf.write_bytes(image)
        ir = root / "ee/ir"
        run([recomp, elf, ir])
        meta = ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(meta, elf)
        metadata = json.loads(meta.read_text(encoding="utf-8"))
        hashes = {fn["ir_path"]: digest(ir / fn["ir_path"]) for fn in metadata["functions"]}
        shared_ee_ir.publish(meta, run_game.ir_generation_inputs(elf, source, recomp), hashes)
        cache = root / "cache"
        cache.mkdir()
        generation = cache / "generation-base"
        run([cli, "prepare-generation", elf, meta, recomp, source, tools, compiler, generation, 0, 2])
        run([cli, "activate-generation", elf, meta, recomp, source, tools, compiler,
             cache, 0, generation.name, digest(generation / "generation.json")])
        patches = root / "patches"
        patches.mkdir()
        _, identity = game_identity(elf)
        pnach = patches / (identity["crc"] + ".pnach")
        raw = b"[code]\npatch=1,EE,20100060,extended,26100002\n[ram]\npatch=1,EE,20100080,extended,12345678\n"
        pnach.write_bytes(raw)
        receipt, projected = project.projection_report(image, parse_pnach(raw), ["code"], normalize=True, project=True)
        reference = root / "reference"
        records = stage_replacements(reference, projected, receipt, metadata, recomp, run)
        plan, status = patch_jit.prepare_live_groups(image, parse_pnach(raw), ["code"], ["ram"], receipt, records)
        assert status["allowed"] == 3
        args = [cli, "run-active-combined-jit-groups", elf, meta, recomp, source, tools, compiler,
                cache, 0, runner, digest(runner)]
        pointer = (cache / "native-active.json").read_bytes()
        before = {path.name: digest(path) for path in ir.iterdir() if path.is_file()}
        for second_mask, expected_code, expected_ram in ((1, 3, 0x3456789a), (2, 2, 0x12345678)):
            session = root / f"groups-{second_mask}"
            result = json.loads(run([*args, session, 4096, 120000, patches, digest(pnach), bridge, digest(bridge),
                                     "--live-mask=1", f"--live-mask={second_mask}", "code", "--", "ram"]))
            assert result["exit_code"] == 3 and not result["timed_out"]
            assert result["live_groups"]["status"] == status
            assert result["live_groups"]["active_mask"] == second_mask
            assert [ack["mask"] for ack in result["live_groups"]["acknowledgements"]] == [3, 1, second_mask]
            control = session / "live/control"
            assert (control / "group-plan.txt").read_bytes() == plan
            for index, mask in enumerate((3, 1, second_mask)):
                assert (control / f"ack-{index}.txt").read_bytes() == f"{mask}\n".encode()
            report = json.loads((session / "runner-report.json").read_text())
            assert report["gpr_lo"][16] == expected_code and report["gpr_lo"][3] == expected_ram, report
            assert report["gs_fields_started"] >= 3
        assert (cache / "native-active.json").read_bytes() == pointer
        assert before == {path.name: digest(path) for path in ir.iterdir() if path.is_file()}
        invalid = root / "invalid-mask"
        result = subprocess.run([str(x) for x in [*args, invalid, 4096, 120000,
            patches, digest(pnach), bridge, digest(bridge), "--live-mask=4", "code", "--", "ram"]],
            capture_output=True)
        assert result.returncode != 0 and not (invalid / "runner.log").exists(), result


def initial_preparation(cli, recomp, compiler, runner, bridge):
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"
    with tempfile.TemporaryDirectory(prefix="native-initial-preparation-") as temp:
        root = Path(temp).resolve()
        disc = root / "Disc with spaces"
        disc.mkdir()
        elf = disc / "GAME.ELF"
        make_vsync_elf(elf, 1)
        (disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\\\GAME.ELF;1\n", encoding="ascii")
        game, identity = game_identity(elf)
        args = [cli, "prepare-disc", root, disc, recomp, source, tools, compiler, 0, 2, 120000]
        # Maintenance-only modes must not implicitly lower a cold cache.
        for mode in ("existing", "reuse", "relink", "recover", "invalid"):
            denied = subprocess.run([str(x) for x in [*args, mode]], capture_output=True)
            assert denied.returncode != 0, (mode, denied)
            assert not (root / "generated" / game / "ee/ir").exists()
        auto_settings = root / "automatic-settings.json"
        auto_config = {"discard_card_writes": True,
                       "runtime": {"session_mode": "Automatic", "window": "0", "snapshot": "0",
                                   "numeric_max_expansion_dispatches": "9",
                                   "numeric_max_replay_dispatches": "16",
                                   "numeric_boot_timeout_seconds": "120"}}
        # Matched replay may never seed a fresh guest function inventory.
        matched_settings = root / "matched-settings.json"
        matched_config = {"runtime": {"session_mode": "Matched neutral/Cross",
                                      "numeric_max_replay_dispatches": "1",
                                      "numeric_boot_timeout_seconds": "120",
                                      "pad_profile": "Scripted"}}
        matched_settings.write_text(json.dumps(matched_config), encoding="utf-8")
        matched_dest = root / "matched-cold"
        matched_command = [cli, "run-disc-session", root, disc, recomp, source, tools, compiler,
                           0, 2, runner, digest(runner), matched_dest, matched_settings, 128]
        denied = subprocess.run([str(x) for x in matched_command], capture_output=True)
        assert denied.returncode != 0 and not matched_dest.exists(), denied
        assert not (root / "generated" / game / "ee/ir").exists()
        auto_settings.write_text(json.dumps(auto_config), encoding="utf-8")
        auto_dest = root / "automatic-cold"
        auto_command = [cli, "run-disc-session", root, disc, recomp, source, tools, compiler,
                        0, 2, runner, digest(runner), auto_dest, auto_settings, 0]
        # The production command-line adapter resolves the same native tools
        # itself; all execution and receipt validation is the same path.
        config_command = [cli, "run-disc-config", root, disc, recomp.parent, "Release",
                          source, tools, compiler, auto_dest, auto_settings, "auto", 2, 0]
        bad_config = list(config_command)
        bad_config[5] = "../wrong"
        denied = subprocess.run([str(x) for x in bad_config], capture_output=True)
        assert denied.returncode != 0 and not auto_dest.exists()
        # Both adapters borrow the same named session arguments. Invalid
        # profile/worker/budget values must fail identically before any
        # preparation, even through the streaming command aliases.
        for stream in (False, True):
            for direct_index, configured_index in ((8, 11), (9, 12), (14, 13)):
                direct_bad = list(auto_command)
                configured_bad = list(config_command)
                if stream:
                    direct_bad[1] += "-stream"
                    configured_bad[1] += "-stream"
                direct_bad[direct_index] = "invalid"
                configured_bad[configured_index] = "invalid"
                a = subprocess.run([str(x) for x in direct_bad], capture_output=True)
                b = subprocess.run([str(x) for x in configured_bad], capture_output=True)
                assert a.returncode == b.returncode == 1 and not a.stdout and not b.stdout
                assert a.stderr == b.stderr
                assert a.stderr.rstrip() == b"Native LLVM emission refused: invalid numeric argument"
                assert not auto_dest.exists()
                assert not (root / "generated" / game / "ee/ir").exists()
        auto = json.loads(run(config_command))
        assert auto["automatic_selection"] == "Full replay"
        assert not auto["session"]["replay_plan"]["quick_probe"]
        assert not auto["session"]["replay_plan"]["automatic_pending"]
        assert auto["session"]["max_dispatches"] == 16
        assert "--trace" in auto["session"]["runner_arguments"]
        assert auto["session"]["report"] is not None and not auto["session"]["timed_out"]
        assert not (auto_dest / "probe-summary.json").exists()
        cold = auto["preparation"]
        assert cold["schema"] == "ps2-native-disc-preparation-v1"
        assert cold["elf_identity"] == identity and cold["game"] == game
        assert not cold["ir_hit"] and not cold["generation_hit"] and not cold["runtime_launch_allowed"]
        work = root / "generated" / game / "ee"
        ir = work / "ir"
        meta = ir / "ee_functions.json"
        cache = work / "native-sdk/profile-0"
        assert Path(cold["metadata"]) == meta and Path(cold["cache"]) == cache
        for directory in (work.parent, root / "runtime" / game):
            assert json.loads((directory / "elf-identity.json").read_text()) == identity
        assert not (work / ".native-ir-pending").exists()
        reference = root / "reference-ir"
        run([recomp, elf, reference])
        reference_meta = reference / "ee_functions.json"
        shared_ee_ir.normalize_metadata(reference_meta, elf)
        expected = json.loads(reference_meta.read_text(encoding="utf-8"))
        actual = json.loads(meta.read_text(encoding="utf-8"))
        assert actual["functions"] == expected["functions"]
        assert shared_ee_ir.elf_path(actual, ir) == elf
        hashes = {fn["ir_path"]: digest(ir / fn["ir_path"]) for fn in actual["functions"]}
        assert hashes == {fn["ir_path"]: digest(reference / fn["ir_path"]) for fn in expected["functions"]}
        sources = run_game.ir_generation_inputs(elf, source, recomp)
        state = shared_ee_ir.current_state(meta, sources, hashes)
        assert state["history"][digest(meta)] == {"count": len(hashes), "map": shared_ee_ir.map_digest(actual)}
        before = {path.relative_to(work).as_posix(): digest(path)
                  for path in work.rglob("*") if path.is_file()}
        warm = json.loads(run(args))
        assert warm["ir_hit"] and warm["generation_hit"] and warm["selection"] == cold["selection"]
        assert before == {path.relative_to(work).as_posix(): digest(path)
                          for path in work.rglob("*") if path.is_file()}
        for mode in ("prepare", "existing", "reuse"):
            maintenance = json.loads(run([*args, mode]))
            assert maintenance["selection"] == warm["selection"]
            assert maintenance["ir_hit"] and maintenance["generation_hit"]
            assert not maintenance["runtime_launch_allowed"]
        assert before == {path.relative_to(work).as_posix(): digest(path)
                          for path in work.rglob("*") if path.is_file()}
        # The configuration-aware maintenance adapter uses the same locked
        # engine and does not need an EE runner. Exercise the actual single-
        # config build and an isolated multi-config recompiler-only layout.
        maintenance_config = [cli, "prepare-disc-config", root, disc, recomp.parent,
                              "Release", source, tools, compiler, 0, 2, 120000]
        configured = json.loads(run([*maintenance_config, "reuse"]))
        assert configured["selection"] == warm["selection"]
        assert configured["ir_hit"] and configured["generation_hit"]
        assert not configured["runtime_launch_allowed"]
        isolated = root / "Recompiler only"
        (isolated / "Release").mkdir(parents=True)
        (isolated / "CMakeCache.txt").write_text(
            "CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release\n", encoding="ascii")
        shutil.copyfile(recomp, isolated / "Release" / recomp.name)
        # Preserve executable permissions on POSIX, though warm reuse must
        # not execute the recompiler.
        shutil.copymode(recomp, isolated / "Release" / recomp.name)
        alternate = list(maintenance_config)
        alternate[4] = isolated.relative_to(root)
        assert not (isolated / "Release" / runner.name).exists()
        configured = json.loads(run([*alternate, "reuse"]))
        assert configured["selection"] == warm["selection"]
        assert not configured["runtime_launch_allowed"]
        for index, invalid in ((4, root / "missing build"), (5, "../wrong")):
            rejected = list(maintenance_config)
            rejected[index] = invalid
            denied = subprocess.run([str(x) for x in [*rejected, "reuse"]], capture_output=True)
            assert denied.returncode != 0 and not denied.stdout, denied
        assert before == {path.relative_to(work).as_posix(): digest(path)
                          for path in work.rglob("*") if path.is_file()}
        missing_profile = list(args)
        missing_profile[8] = 1
        denied = subprocess.run([str(x) for x in [*missing_profile, "reuse"]], capture_output=True)
        assert denied.returncode != 0
        assert not (work / "native-sdk/profile-1/native-active.json").exists()
        # Warm preparation may reuse its own opening IR authentication,
        # but never a previous process's content hashes. Preserve the
        # timestamp and length while corrupting both IR and native object.
        active = cache / "native-active.json"
        generation = cache / warm["selection"]["pointer"]["generation"]
        row = json.loads((generation / "batch/native-batch.json").read_text())["modules"][0]
        for path in (ir / actual["functions"][0]["ir_path"],
                     generation / "batch" / row["name"] / row["receipt"]["object"]):
            old = path.read_bytes()
            stamp = path.stat()
            path.write_bytes(bytes([old[0] ^ 1]) + old[1:])
            os.utime(path, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
            denied = subprocess.run([str(x) for x in args], capture_output=True)
            assert denied.returncode != 0, denied
            assert digest(active) == before[active.relative_to(work).as_posix()]
            path.write_bytes(old)
        assert json.loads(run(args))["selection"] == warm["selection"]
        # Opted-in warm preparation must preserve the selection and reject
        # same-size restored-mtime mutations, even after a proof is saved.
        incremental_env = dict(os.environ, PS2_CPP23_INCREMENTAL_VALIDATION="1")
        def incremental_prepare():
            return subprocess.run([str(x) for x in args], env=incremental_env,
                                  capture_output=True, timeout=120)
        for _ in range(2):
            checked = incremental_prepare()
            assert checked.returncode == 0, checked.stderr
            assert json.loads(checked.stdout)["selection"] == warm["selection"]
        proof = cache / (".ntfs-proof-" + generation.name + ".bin")
        if sys.platform != "win32":
            assert not proof.exists()
        for path in (ir / actual["functions"][0]["ir_path"],
                     generation / "batch" / row["name"] / row["receipt"]["object"]):
            old = path.read_bytes()
            stamp = path.stat()
            path.write_bytes(bytes([old[0] ^ 1]) + old[1:])
            os.utime(path, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
            denied = incremental_prepare()
            assert denied.returncode != 0, denied
            assert digest(active) == before[active.relative_to(work).as_posix()]
            path.write_bytes(old)
        if proof.exists():
            proof.write_bytes(b"corrupt proof")
            checked = incremental_prepare()
            assert checked.returncode == 0, checked.stderr
            assert json.loads(checked.stdout)["selection"] == warm["selection"]
        # The ordinary (non-opt-in) checks below still compare the exact
        # original inventory snapshot. Remove only this fixture's optional
        # proof; no canonical artifact or generation is touched.
        if proof.exists():
            proof.unlink()
        auto_command[12] = root / "automatic-warm"
        auto = json.loads(run(auto_command))
        assert auto["automatic_selection"] == "Quick probe"
        assert auto["preparation"]["ir_hit"] and auto["preparation"]["generation_hit"]
        assert auto["session"]["replay_plan"]["quick_probe"]
        assert auto["session"]["max_dispatches"] == 9
        assert "--trace" not in auto["session"]["runner_arguments"]
        assert (auto_command[12] / "probe-summary.json").is_file()
        session = root / "native-session"
        result = json.loads(run([cli, "run-active", elf, meta, recomp, source, tools, compiler,
                                 cache, 0, runner, digest(runner), session, 16, 120000]))
        assert result["report"] is not None and not result["timed_out"]
        assert result["exit_code"] not in (1, 2)
        # Use the real Full replay settings on the authenticated warm cache.
        # Headless fixture deliberately disables WebGPU and card writes.
        settings = root / "native-settings.json"
        card = root / "card.raw"
        card.write_bytes(bytes(8650752))
        config = {"aspect": "16:9", "scale": "2", "texture_upscale": "2",
                  "deinterlace": "1", "speed": "0", "memcard": str(card),
                  "discard_card_writes": True,
                  "runtime": {"window": "0", "snapshot": "0", "pad_profile": "Cross replay",
                              "numeric_max_replay_dispatches": "16",
                              "numeric_boot_timeout_seconds": "120"}}
        settings.write_text(json.dumps(config), encoding="utf-8")
        production = root / "native-replay"
        command = [cli, "run-disc-session", root, disc, recomp, source, tools, compiler,
                   0, 2, runner, digest(runner), production, settings, 0]
        card_hash = digest(card)
        matched_settings.write_text(json.dumps(dict(matched_config, memcard=str(card))), encoding="utf-8")
        matched_dest = root / "matched"
        matched_command[12] = matched_dest
        matched = json.loads(run(matched_command))
        pair = matched["comparison"]
        assert pair == json.loads((matched_dest / "comparison.json").read_text())
        assert pair["schema"] == "ps2-native-matched-replays-v1"
        assert pair["max_dispatches"] == 1 and not pair["guest_cache_rebuilt_during_replays"]
        assert pair["selection"] == cold["selection"]
        for arm, evidence in pair["results"].items():
            directory = matched_dest / evidence["directory"]
            receipt = json.loads((directory / "session.json").read_text())
            assert evidence["receipt_sha256"] == digest(directory / "session.json")
            assert evidence["report_sha256"] == digest(directory / "runner-report.json")
            assert receipt["selection"] == pair["selection"] and receipt["miss_budget"] == 0
            assert receipt["publication"] is None and evidence["dispatches"] == 1
            assert "--trace" not in receipt["runner_arguments"]
            assert "--memcard-discard-writes" in receipt["runner_arguments"]
            assert not any(arg.startswith("--gs-") for arg in receipt["runner_arguments"])
            assert "PS2_PAD0_SCRIPT" not in receipt["runner_environment"]
            assert ("PS2_PAD0_CROSS_FIRST_POLL" in receipt["runner_environment"]) == (arm == "cross")
            assert ("PS2_PAD0_CROSS_POLL_COUNT" in receipt["runner_environment"]) == (arm == "cross")
        assert set(pair["results"]) == {"neutral", "cross"}
        assert digest(card) == card_hash
        assert before == {path.relative_to(work).as_posix(): digest(path)
                          for path in work.rglob("*") if path.is_file()}
        # The matched replay above must preserve the entire original cache.
        # Only now deliberately create/relink another SDK profile. Keep
        # every pre-existing path byte-identical and allow additions solely
        # under the explicitly requested new profile.
        profile_prepared = json.loads(run([*missing_profile, "existing"]))
        assert profile_prepared["ir_hit"] and not profile_prepared["generation_hit"]
        profile_cache = Path(profile_prepared["cache"])
        old_pointer = (profile_cache / "native-active.json").read_bytes()
        old_generation = profile_prepared["selection"]["pointer"]["generation"]
        relinked = json.loads(run([*missing_profile, "relink"]))
        assert relinked["ir_hit"] and not relinked["generation_hit"]
        assert not relinked["runtime_launch_allowed"]
        assert relinked["recovery"]["schema"] == "ps2-native-sdk-relink-v1"
        assert not relinked["recovery"]["guest_ir_rebuilt"]
        new_generation = relinked["selection"]["pointer"]["generation"]
        assert old_generation != new_generation
        assert (profile_cache / old_generation / "generation.json").is_file()
        assert (profile_cache / new_generation / "previous-native-active.json").read_bytes() == old_pointer
        assert {fn["ir_path"]: digest(ir / fn["ir_path"]) for fn in actual["functions"]} == hashes
        assert json.loads(run([*missing_profile, "reuse"]))["selection"] == relinked["selection"]
        after_maintenance = {path.relative_to(work).as_posix(): digest(path)
                             for path in work.rglob("*") if path.is_file()}
        assert all(after_maintenance.get(name) == value for name, value in before.items())
        added = after_maintenance.keys() - before.keys()
        assert added and all(name.startswith("native-sdk/profile-1/") for name in added)
        # The supervisor must not inherit an unrelated patch, card or GPU setting.
        dirty = dict(os.environ, PS2_MEMCARD=str(root / "missing.raw"),
                     PS2_EE_JIT_LIBRARY=str(root / "missing.dll"), EE_WEBGPU_ASPECT="invalid")
        completed = subprocess.run([str(x) for x in command], env=dirty,
                                   capture_output=True, encoding="utf-8", timeout=180)
        assert completed.returncode == 0, completed
        replay = json.loads(completed.stdout)
        assert replay["preparation"]["generation_hit"]
        assert replay["preparation"] == warm
        session_receipt = replay["session"]
        assert session_receipt["schema"] == "ps2-native-replay-session-v1"
        assert session_receipt["report"] is not None and not session_receipt["timed_out"]
        assert session_receipt["exit_code"] not in (1, 2), (production / "runner.log").read_text(errors="replace")
        plan = session_receipt["replay_plan"]
        assert plan["max_dispatches"] == 16 and plan["timeout_ms"] == 120000
        assert plan["environment"]["PS2_MEMCARD"] == str(card)
        assert plan["environment"]["PS2_PAD0_CROSS_FIRST_POLL"] == "200"
        assert plan["environment"]["PS2_PAD0_CROSS_POLL_COUNT"] == "8"
        assert plan["environment"]["EE_WEBGPU_ASPECT"] == "16:9"
        assert "--hle-startup" in plan["arguments"] and "--kseg-ram" in plan["arguments"]
        assert "--loop-budget=1000000" in plan["arguments"]
        assert "--sif-poll-limit=2048" in plan["arguments"]
        assert "--gs-webgpu-window" not in plan["arguments"]
        assert not any(x.startswith("--gs-webgpu-snapshot=") for x in plan["arguments"])
        assert all(key.startswith(("PS2_", "EE_WEBGPU_")) for key in plan["environment"])
        assert "PS2_EE_JIT_LIBRARY" not in plan["environment"]
        assert digest(card) == card_hash
        # Independent direct runner with the same full HLE configuration.
        reference_report = root / "native-replay-reference.json"
        direct_env = {k: v for k, v in os.environ.items()
                      if not k.startswith(("PS2_", "EE_WEBGPU_")) and k != "LLVM_PROFILE_FILE"}
        direct_env.update(plan["environment"])
        direct = subprocess.run([str(runner), str(elf), replay["preparation"]["selection"]["library"],
            "--max-dispatches=16", "--loop-budget=1000000", "--loop-yield-resumes=16",
            "--sif-poll-limit=2048", "--hle-startup", "--kseg-ram", "--ee-clock=reference-compat",
            "--trace", f"--disc-folder={disc}", f"--report={reference_report}", "--memcard-discard-writes"],
            cwd=root, env=direct_env, capture_output=True, timeout=120)
        assert direct.returncode == session_receipt["exit_code"], direct.stderr
        a = json.loads((production / "runner-report.json").read_text())
        b = json.loads(reference_report.read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert a[key] == b[key], key
        assert digest(card) == card_hash
        stream_session = root / "stream-replay"
        stream_command = list(command)
        stream_command[1] = "run-disc-session-stream"
        stream_command[12] = stream_session
        streamed = subprocess.run([str(x) for x in stream_command], env=dirty, capture_output=True,
                                  timeout=180)
        assert streamed.returncode == session_receipt["exit_code"], streamed.stderr
        raw_output = streamed.stdout.replace(b"\r\n", b"\n")
        for stage in (b"Inspecting disc and shared IR", b"Deferring warm authentication to runtime admission",
                      b"Warm generation pending runtime admission", b"Authenticating native generation",
                      b"Native library ready", b"Executing guest", b"Finishing session", b"Session receipt published"):
            assert b"Native backend: " + stage in raw_output, raw_output[-4096:]
        startup = raw_output.split(b"Native backend: Executing guest", 1)[0]
        assert startup.count(b"Generation validation receipt (") == 1, startup[-4096:]
        assert startup.count(b"Generation validation native object inventory and link plan (") == 1
        assert startup.count(b"Generation validation closing source and library verification (") == 1
        # Deferred preparation is not admission: the real warm replay must
        # still reject same-size, restored-mtime source and object mutations.
        for index, path in enumerate((ir / actual["functions"][0]["ir_path"],
                     generation / "batch" / row["name"] / row["receipt"]["object"])):
            old = path.read_bytes()
            stamp = path.stat()
            tampered_session = root / f"deferred-tampered-{index}"
            tampered_command = list(stream_command)
            tampered_command[12] = tampered_session
            try:
                path.write_bytes(bytes([old[0] ^ 1]) + old[1:])
                os.utime(path, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
                denied = subprocess.run([str(x) for x in tampered_command], env=dirty, capture_output=True,
                                        timeout=180)
                assert denied.returncode != 0 and not tampered_session.exists(), denied
                assert b"Native backend: Executing guest" not in denied.stdout
                assert digest(active) == before[active.relative_to(work).as_posix()]
            finally:
                path.write_bytes(old)
        assert (stream_session / "runner.log").read_bytes().replace(b"\r\n", b"\n") in raw_output
        streamed_receipt = json.loads((stream_session / "session.json").read_text())
        assert streamed_receipt["exit_code"] == session_receipt["exit_code"]
        assert streamed_receipt["log_sha256"] == digest(stream_session / "runner.log")
        assert digest(card) == card_hash
        invalid = root / "invalid-replay"
        bad_command = list(command)
        bad_command[12] = invalid
        for change in ({"aspect": "bad"}, {"memcard": str(elf)}, {"unknown": "x"},
                       {"runtime": {"session_mode": "Recover translation cache", "accept_ir": "1"}},
                       {"runtime": {"unpatched_orc": "1"}},
                       {"runtime": {"numeric_boot_timeout_seconds": "86401"}}):
            settings.write_text(json.dumps(dict(config, **change)), encoding="utf-8")
            denied = subprocess.run([str(x) for x in bad_command], capture_output=True)
            assert denied.returncode != 0 and not invalid.exists(), denied
        # The native disc entry point must route the same authenticated
        # patch admission paths, with actual VBlank execution and UI catalogue.
        patches = root / "patches"
        patches.mkdir()
        pnach = patches / (identity["crc"] + ".pnach")
        pnach.write_bytes(b"[code]\npatch=1,EE,20100040,extended,26100002\n"
                          b"[ram]\npatch=1,EE,20100080,extended,12345678\n"
                          b"[mixed]\npatch=1,EE,20100040,extended,26100002\n"
                          b"patch=1,EE,20100080,extended,12345678\n")
        key = digest(elf) + ":" + digest(pnach)
        patch_config = dict(config, runtime=dict(config["runtime"],
            numeric_max_replay_dispatches="2048", runtime_idle_skip="0", pad_profile="Neutral"))
        def replay_patch(name, mode, groups, live=False, budget=0, overrides=None, ok=True, toggles=None,
                         stream=False):
            patch = {"directory": str(patches), "catalogue_key": key,
                     "mode": mode, "groups": groups, "live": live}
            if mode == "hybrid-jit":
                patch.update(bridge=str(bridge), bridge_sha256=digest(bridge))
            if overrides:
                patch.update(overrides)
            runtime = dict(patch_config["runtime"])
            if toggles:
                runtime.update(toggles)
            settings.write_text(json.dumps(dict(patch_config, patch=patch, runtime=runtime)), encoding="utf-8")
            dest = root / name
            args = list(command)
            args[12], args[14] = dest, budget
            if stream:
                args[1] = "run-disc-session-stream"
            process = subprocess.run([str(x) for x in args], capture_output=True,
                                     encoding="utf-8", errors="replace", timeout=180)
            if not ok:
                assert process.returncode != 0 and not (dest / "runner.log").exists(), process
                return
            if stream:
                assert process.returncode == 3, process
                session = json.loads((dest / "session.json").read_text())
                startup = process.stdout.split("Native backend: Executing guest", 1)[0]
                assert "Native backend: Executing guest" in process.stdout, process.stdout
                assert startup.count("Generation validation receipt (") == 2
                assert startup.count("Generation validation shared IR and source fingerprints (") == 1
                assert startup.count("Generation validation reuse verified source inventory (") == 1
                assert startup.count("Generation validation native object inventory and link plan (") == 2
                assert startup.count("Generation validation closing source and library verification (") == 2
            else:
                assert process.returncode == 0, process
                session = json.loads(process.stdout)["session"]
            report = json.loads((dest / "runner-report.json").read_text())
            assert session["exit_code"] == 3 and not session["timed_out"], (session, report)
            assert report["gs_fields_started"] >= 2, report
            assert session["replay_plan"]["patch"]["catalogue_key"] == key
            assert session["runner_arguments"].count("--hle-startup") == 1
            assert session["runner_arguments"].count("--loop-budget=1000000") == 1
            assert digest(card) == card_hash
            return session, report

        ram, state = replay_patch("replay-ram", "authenticated", ["ram"])
        assert state["gpr_lo"][16] == 2 and state["gpr_lo"][3] == 0x12345678
        assert ram["data_patch"] is not None and ram["code_patch"] is None
        sparse, state = replay_patch("replay-sparse", "sparse-aot", ["code"])
        assert state["gpr_lo"][16] == 3 and sparse["projected_link"]["admission"] is not None
        sparse_warm, state = replay_patch("replay-sparse-warm", "sparse-aot", ["code"])
        assert state["gpr_lo"][16] == 3 and sparse_warm["patch_stage_cache"] == {
            "key": sparse["patch_stage_cache"]["key"], "hit": True}
        stage_key = sparse["patch_stage_cache"]["key"]
        stage_dir = cache / "patch-aot-stages" / stage_key[:32]
        assert json.loads((stage_dir / "manifest.json").read_text())["key"] == stage_key
        hybrid, state = replay_patch("replay-hybrid", "hybrid-jit", ["ram", "code"], live=True)
        assert state["gpr_lo"][16] == 3 and state["gpr_lo"][3] == 0x12345678
        assert hybrid["live_groups"]["active_mask"] == 3
        assert [ack["mask"] for ack in hybrid["live_groups"]["acknowledgements"]] == [3]
        assert (root / "replay-hybrid/live/native-groups.txt").is_file()
        assert hybrid["runner_environment"]["PS2_EE_JIT_LIBRARY"] == str(bridge)
        hybrid_warm, state = replay_patch("replay-hybrid-warm", "hybrid-jit", ["ram", "code"],
                                          live=True, stream=True)
        assert state["gpr_lo"][16] == 3 and state["gpr_lo"][3] == 0x12345678
        assert hybrid_warm["patch_stage_cache"] == {"key": hybrid["patch_stage_cache"]["key"], "hit": True}
        assert hybrid_warm["orc_object_cache"] == hybrid["orc_object_cache"]
        assert list(Path(hybrid_warm["orc_object_cache"]).glob("*.obj"))
        assert "EE ORC object cache: hits=1 misses=0 writes=0 " in (
            root / "replay-hybrid-warm/runner.log").read_text(errors="replace")
        sparse_live, state = replay_patch("sparse-live", "sparse-aot", ["code"], live=True)
        assert state["gpr_lo"][16] == 3 and sparse_live["live_groups"]["active_mask"] == 1
        assert [ack["mask"] for ack in sparse_live["live_groups"]["acknowledgements"]] == [1]
        for mode in ("hybrid-jit", "sparse-aot"):
            toggled, state = replay_patch("toggle-" + mode, mode, ["code"],
                                          toggles={"hybrid_toggle": "2"})
            assert state["gpr_lo"][16] == 2, state
            assert "--patch-jit-toggle-field=2" in toggled["runner_arguments"]
            assert "EE patch JIT toggle summary: completed=1 requested=1" in (
                root / ("toggle-" + mode) / "runner.log").read_text(errors="replace")
        paused, state = replay_patch("pause-ram", "hybrid-jit", ["code", "ram"],
                                     toggles={"hybrid_data_toggle": "2"})
        assert state["gpr_lo"][16] == 3 and state["gpr_lo"][3] == 0x12345678
        assert "--patch-data-toggle-field=2" in paused["runner_arguments"]
        assert "EE data patch toggle summary: completed=1 requested=1" in (
            root / "pause-ram/runner.log").read_text(errors="replace")
        for name, groups, live, budget, toggles in (
            ("toggle-unordered", ["code"], False, 0, {"hybrid_toggle": "3,2"}),
            ("toggle-combined", ["code", "ram"], False, 0, {"hybrid_toggle": "2"}),
            ("toggle-live", ["code"], True, 0, {"hybrid_toggle": "2"}),
            ("toggle-discovery", ["code"], False, 1, {"hybrid_toggle": "2"}),
            ("toggle-missing-ram", ["code"], False, 0, {"hybrid_data_toggle": "2"}),
            ("toggle-both", ["code", "ram"], False, 0, {"hybrid_toggle": "2", "hybrid_data_toggle": "2"})):
            replay_patch(name, "hybrid-jit", groups, live=live, budget=budget, toggles=toggles, ok=False)
        replay_patch("bad-patch-key", "hybrid-jit", ["code"], overrides={"catalogue_key": "bad"}, ok=False)
        replay_patch("bad-patch-bridge", "hybrid-jit", ["code"], overrides={"bridge_sha256": "0" * 64}, ok=False)
        replay_patch("full-pair-missing", "authenticated", ["code"], ok=False)
        full, state = replay_patch("full-pair-cold", "authenticated", ["code", "ram"],
                                   overrides={"prepare_missing": True})
        assert state["gpr_lo"][16] == 3 and state["gpr_lo"][3] == 0x12345678
        assert not full["patch_stage_cache"]["hit"] and not full["projected_link"]["sparse_lowering"]
        assert full["projected_link"]["total_functions"] == full["projected_link"]["linked_functions"]
        assert full["projected_link"]["admission"] is None
        assert full["code_patch"]["plan"] == hybrid["code_patch"]["plan"]
        assert full["data_patch"]["plan"] == hybrid["data_patch"]["plan"]
        warm_full, state = replay_patch("full-pair-warm", "authenticated", ["code", "ram"])
        assert state["gpr_lo"][16] == 3 and state["gpr_lo"][3] == 0x12345678
        assert warm_full["patch_stage_cache"] == {"key": full["patch_stage_cache"]["key"], "hit": True}
        assert warm_full["projected_link"]["library_sha256"] == full["projected_link"]["library_sha256"]
        assert not (root / "full-pair-warm/projected/recompiler.log").exists()
        full_stage = cache / "patch-full-stages" / full["patch_stage_cache"]["key"][:32]
        manifest = json.loads((full_stage / "manifest.json").read_text())
        assert manifest["schema"] == "ps2-native-full-stage-cache-v1"
        lib = full_stage / manifest["receipt"]["library"]
        saved_lib = lib.read_bytes()
        try:
            lib.write_bytes(saved_lib + b"corrupt")
            replay_patch("full-pair-corrupt", "authenticated", ["code", "ram"],
                         overrides={"prepare_missing": True}, ok=False)
        finally:
            lib.write_bytes(saved_lib)
        replay_patch("full-pair-live", "authenticated", ["code"], live=True, ok=False)
        replay_patch("full-pair-discovery", "authenticated", ["code"], budget=1, ok=False)
        mixed, mixed_state = replay_patch("replay-mixed", "hybrid-jit", ["mixed"])
        assert mixed_state["gpr_lo"][16] == 3 and mixed_state["gpr_lo"][3] == 0x12345678
        assert mixed["replay_plan"]["patch"]["partition_mixed"]
        assert mixed["code_patch"]["groups"] == ["mixed"] and mixed["code_patch"]["partition_mixed"]
        assert mixed["data_patch"]["groups"] == ["mixed"] and mixed["data_patch"]["partition_mixed"]
        assert mixed["code_patch"]["plan"] == hybrid["code_patch"]["plan"]
        assert mixed["data_patch"]["plan"] == hybrid["data_patch"]["plan"]
        assert mixed["code_patch"]["projected_elf_sha256"] == hybrid["code_patch"]["projected_elf_sha256"]
        for field in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status", "gpr_lo"):
            hybrid_state = json.loads((root / "replay-hybrid/runner-report.json").read_text())
            assert mixed_state[field] == hybrid_state[field], field
        mixed_warm, state = replay_patch("replay-mixed-warm", "hybrid-jit", ["mixed"])
        assert state["gpr_lo"][16] == 3 and state["gpr_lo"][3] == 0x12345678
        assert mixed_warm["patch_stage_cache"] == {"key": mixed["patch_stage_cache"]["key"], "hit": True}
        assert mixed_warm["orc_object_cache"] == hybrid["orc_object_cache"]
        replay_patch("bad-mixed-live", "hybrid-jit", ["mixed"], live=True, ok=False)
        replay_patch("bad-mixed-toggle", "hybrid-jit", ["mixed"], toggles={"hybrid_data_toggle": "2"}, ok=False)
        replay_patch("bad-mixed-overlap", "hybrid-jit", ["mixed", "ram"], ok=False)
        replay_patch("bad-mixed-overlay", "sparse-aot", ["mixed"], ok=False)
        replay_patch("bad-patch-combined-overlay", "sparse-aot", ["code", "ram"], ok=False)
        replay_patch("bad-patch-live-discover", "hybrid-jit", ["code"], live=True, budget=1, ok=False)
        replay_patch("bad-patch-ram-discover", "authenticated", ["ram"], budget=1, ok=False)
        # Unidentified directories and corrupt existing IR are never adopted.
        other = root / "unidentified"
        unknown = other / "generated" / game
        unknown.mkdir(parents=True)
        (unknown / "sentinel.txt").write_text("preserve", encoding="ascii")
        denied = subprocess.run([str(x) for x in [cli, "prepare-disc", other, *args[3:]]],
                                capture_output=True)
        assert denied.returncode != 0 and not denied.stdout, denied
        assert (unknown / "sentinel.txt").read_text() == "preserve"
        assert not (unknown / "elf-identity.json").exists()
        module = ir / next(iter(hashes))
        saved = module.read_bytes()
        pointer = (cache / "native-active.json").read_bytes()
        try:
            module.write_bytes(saved + b"\n; altered IR\n")
            denied = subprocess.run([str(x) for x in args], capture_output=True)
            assert denied.returncode != 0 and not denied.stdout, denied
            assert (cache / "native-active.json").read_bytes() == pointer
        finally:
            module.write_bytes(saved)
        assert json.loads(run(args))["generation_hit"]

        # Explicit SDK recovery repairs a damaged native pointer without
        # modifying the known guest IR, old generation or other profiles.
        recovery_settings = root / "recovery-settings.json"
        recovery_settings.write_text(json.dumps({"runtime": {
            "session_mode": "Recover translation cache",
            "numeric_boot_timeout_seconds": "120"}}), encoding="utf-8")
        recovery_dest = root / "sdk-recovery"
        recovery_command = [cli, "run-disc-session", root, disc, recomp, source, tools, compiler,
                            0, 2, runner, digest(runner), recovery_dest, recovery_settings, 128]
        original_ir = {p.name: digest(p) for p in ir.iterdir() if p.is_file()}
        original_generation = cache / cold["selection"]["pointer"]["generation"]
        old_files = {p.relative_to(original_generation).as_posix(): digest(p)
                     for p in original_generation.rglob("*") if p.is_file()}
        active = cache / "native-active.json"
        active.write_bytes(b"damaged pointer\n")
        damaged_hash = digest(active)
        denied = subprocess.run([str(x) for x in args], capture_output=True)
        assert denied.returncode != 0 and digest(active) == damaged_hash
        try:
            module.write_bytes(saved + b"\n; altered IR\n")
            denied = subprocess.run([str(x) for x in recovery_command], capture_output=True)
            assert denied.returncode != 0 and not recovery_dest.exists()
            assert digest(active) == damaged_hash
        finally:
            module.write_bytes(saved)
        recovered = json.loads(run(recovery_command))
        assert recovered == json.loads((recovery_dest / "recovery.json").read_text())
        assert recovered["ir_hit"] and not recovered["generation_hit"]
        recovery = recovered["recovery"]
        assert not recovery["guest_ir_rebuilt"]
        assert recovery["previous_pointer_sha256"] == damaged_hash
        new_generation = cache / recovery["generation"]
        assert new_generation != original_generation
        assert digest(new_generation / recovery["previous_pointer_backup"]) == damaged_hash
        assert recovery == json.loads((new_generation / "recovery.json").read_text())
        assert not (recovery_dest / "runner.log").exists()
        assert recovered["selection"]["pointer"] == json.loads(active.read_text())
        assert recovered["selection"] == json.loads(run(args))["selection"]
        assert original_ir == {p.name: digest(p) for p in ir.iterdir() if p.is_file()}
        assert old_files == {p.relative_to(original_generation).as_posix(): digest(p)
                             for p in original_generation.rglob("*") if p.is_file()}

        # Canonical Direct Game runner: reuse-only never compiles, link-only
        # does not execute, and explicit relink preserves guest IR and prior
        # native generations. The existing runner handles actual guest argv.
        direct_base = [cli, "run-direct-game", root, recomp, source, tools, compiler,
                       runner, digest(runner)]
        direct_args = [str(elf), "--disc-folder=" + str(disc), "--functions=all",
                       "--build-dir=" + str(recomp.parent), "--max-dispatches=16",
                       "--timeout-seconds=120", "--emit-jobs=2", "--emit-opt=0",
                       "--memcard-discard-writes"]
        def direct_command(name, extra):
            return [*direct_base, root / name,
                    *("--direct-arg=" + arg for arg in direct_args + extra)]
        report = root / "runtime" / game / "direct-report.json"
        selected = recovered["selection"]
        direct = json.loads(run(direct_command("direct-game", ["--no-recompile",
                                "--trace", "--report=" + str(report)])))
        receipt = direct["session"]
        assert receipt["schema"] == "ps2-native-direct-game-session-v1"
        assert receipt["selection"] == selected and receipt["report"] is not None
        assert receipt["max_dispatches"] == 16 and not receipt["timed_out"]
        assert "--trace" in receipt["runner_arguments"]
        assert digest(report) == receipt["report"]["sha256"]
        assert receipt["published_outputs"]["--report"]["sha256"] == digest(report)
        denied = subprocess.run([str(x) for x in direct_command("direct-repeat", ["--no-recompile",
            "--report=" + str(report)])], capture_output=True)
        assert denied.returncode != 0 and not (root / "direct-repeat").exists()
        canonical_report = root / "runtime" / game / "first-boot.json"
        canonical_report.write_bytes(report.read_bytes())
        prior_report = digest(canonical_report)
        sidecar = canonical_report.with_name(canonical_report.name + ".pc-profile.csv")
        sidecar.write_bytes(b"prior profile\n")
        prior_sidecar = digest(sidecar)
        repeated = json.loads(run(direct_command("direct-canonical-repeat", ["--no-recompile",
            "--report=" + str(canonical_report)])))["session"]
        outputs = repeated["published_outputs"]
        assert outputs["--report"]["previous_sha256"] == prior_report
        assert digest(root / "direct-canonical-repeat/previous-runner-report.json") == prior_report
        assert digest(canonical_report) == repeated["report"]["sha256"]
        assert outputs["--report.pc-profile.csv"]["previous_sha256"] == prior_sidecar
        assert digest(root / "direct-canonical-repeat/previous-runner-report.json.pc-profile.csv") == prior_sidecar
        if outputs["--report.pc-profile.csv"].get("retired"):
            assert not sidecar.exists()
        else:
            assert digest(sidecar) == outputs["--report.pc-profile.csv"]["sha256"]
        linked = json.loads(run(direct_command("direct-link", ["--link-only", "--no-recompile"])))
        assert linked["schema"] == "ps2-native-direct-link-only-v1"
        assert linked["preparation"]["selection"] == selected
        assert not (root / "direct-link/runner.log").exists()
        denied = subprocess.run([str(x) for x in direct_command("direct-bad", ["--auto-expand-table=129"])],
                                capture_output=True)
        assert denied.returncode != 0 and not (root / "direct-bad").exists()
        previous = digest(active)
        relinked = json.loads(run(direct_command("direct-relink", ["--link-only", "--relink-existing"])))
        assert relinked["preparation"]["recovery"]["schema"] == "ps2-native-sdk-relink-v1"
        assert relinked["preparation"]["recovery"]["previous_pointer_sha256"] == previous
        assert relinked["preparation"]["selection"] != selected
        assert original_ir == {p.name: digest(p) for p in ir.iterdir() if p.is_file()}

        # Boot phases share exactly the authenticated game preparation and
        # append publication. Expansion is headless, and only the final
        # traced replay (or last Quick probe pass) publishes the report.
        direct_base[1] = "run-direct-boot"
        boot_options = ["--no-recompile", "--auto-expand-table=0",
                        "--expansion-passes=2", "--expansion-per-pass=1",
                        "--max-expansion-dispatches=8", "--max-replay-dispatches=16"]
        boot_report = root / "runtime" / game / "direct-boot-report.json"
        boot = json.loads(run(direct_command("direct-boot", boot_options + ["--report=" + str(boot_report)])))
        assert boot["schema"] == "ps2-native-direct-boot-v1"
        assert boot == json.loads((root / "direct-boot/boot-summary.json").read_text())
        assert len(boot["expansion_passes"]) == 1 and boot["final_replay"]["directory"] == "final"
        expansion = json.loads((root / "direct-boot/expansion-1/session.json").read_text())
        final = json.loads((root / "direct-boot/final/session.json").read_text())
        assert expansion["schema"] == final["schema"] == "ps2-native-direct-boot-pass-v1"
        assert expansion["max_dispatches"] == 8 and final["max_dispatches"] == 16
        assert expansion["miss_budget"] == 1 and final["miss_budget"] == 0
        assert "--trace" not in expansion["runner_arguments"] and "--trace" in final["runner_arguments"]
        assert expansion["published_outputs"] == {}
        assert digest(boot_report) == final["report"]["sha256"]
        assert boot["published_outputs"]["--report"]["sha256"] == digest(boot_report)
        catalog = root / "direct-boot/iop-disc-catalog.json"
        assert boot["iop_catalogue"]["sha256"] == digest(catalog)
        assert json.loads(catalog.read_text())["runtime_evidence_source"] == "final-replay-committed-sifrpc"
        assert json.loads((root / "direct-boot/iop-static-catalog.json").read_text())[
            "runtime_evidence_source"] == "static-only"
        quick_report = root / "runtime" / game / "direct-quick-report.json"
        quick = json.loads(run(direct_command("direct-quick", boot_options +
            ["--quick-probe", "--report=" + str(quick_report)])))
        assert quick["quick_probe"] and quick["final_replay"] is None
        assert quick["published_outputs"]["--report"]["sha256"] == digest(quick_report)
        assert not (root / "direct-quick/final").exists()
        assert quick["iop_catalogue"]["runtime_evidence_source"] == "static-only"
        assert (root / "direct-quick/quick-probe-iop-disc-catalog.json").is_file()



def captured_iop(cli, recomp, compiler, runner, bridge):
    # Exercise the actual IOP lifter, SDK object emission, runtime descriptor
    # ABI and guest execution against the legacy Clang O2 reference.
    import ctypes
    from test_iop_capture import fnv
    from build_iop_aot import prepare_captures
    suffix = ".dll" if sys.platform == "win32" else ".so"
    lifter = recomp.with_name("iop_recomp" + recomp.suffix)
    with tempfile.TemporaryDirectory(prefix="native-iop-build-") as temp:
        root = Path(temp).resolve()
        capture = root / "capture"
        capture.mkdir()
        code = struct.pack("<III", 0x24020007, 0x03e00008, 0)
        for stem, name, base in (("one", "test", 0x1000), ("two", "TEST", 0x2000)):
            (capture / (stem + ".bin")).write_bytes(code)
            (capture / (stem + ".json")).write_text(json.dumps({
                "name": name, "base": base, "hash": fnv(code),
                "text_size": len(code), "exports": []}), encoding="utf-8")
        before = {p.name: p.read_bytes() for p in capture.iterdir()}
        reference = root / "reference"
        prepare_captures(capture, reference)
        reference_ir = root / "reference-ir"
        run([lifter, reference, reference_ir])
        out = root / "native"
        command = [cli, "build-iop-aot", capture, lifter, compiler, out]
        receipt = json.loads(run(command))
        assert receipt["complete"] and len(receipt["artifacts"]) == 2
        assert json.loads((out / "modules/native-iop-build.json").read_text()) == receipt
        stage = Path(receipt["evidence"])
        assert not (stage / "modules").exists()
        assert {p.name: digest(p) for p in (stage / "ir").iterdir()} == {
            p.name: digest(p) for p in reference_ir.iterdir()}
        assert before == {p.name: p.read_bytes() for p in capture.iterdir()}

        class Context(ctypes.Structure):
            _fields_ = [(name, ctypes.c_void_p) for name in
                        ("gpr", "hi", "lo", "ram", "cpu", "read", "write")] + [
                        (name, ctypes.c_uint32) for name in
                        ("budget", "executed", "pc", "next_pc", "in_delay", "branch_pc")]

        entry_type = ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.POINTER(Context), ctypes.c_uint32)

        class Module(ctypes.Structure):
            _fields_ = [("name", ctypes.c_char_p), ("base", ctypes.c_uint32),
                        ("size", ctypes.c_uint32), ("hash", ctypes.c_uint64), ("entry", entry_type)]

        def execute(path):
            library = ctypes.CDLL(str(path))
            library.iop_aot_module_count.restype = ctypes.c_uint32
            library.iop_aot_modules.restype = ctypes.POINTER(Module)
            assert library.iop_aot_module_count() == 1
            module = library.iop_aot_modules()[0]
            regs = (ctypes.c_uint32 * 32)()
            hi, lo = ctypes.c_uint32(), ctypes.c_uint32()
            ram = (ctypes.c_uint8 * (2 * 1024 * 1024))()
            regs[31] = 0x3000
            context = Context(ctypes.addressof(regs), ctypes.addressof(hi), ctypes.addressof(lo),
                              ctypes.addressof(ram), None, None, None, 8, 0, 0, 0, 0, 0)
            result = module.entry(ctypes.byref(context), module.base)
            identity = (module.name, module.base, module.size, module.hash)
            state = (result, regs[2], context.executed, context.pc, context.next_pc,
                     context.in_delay, context.branch_pc)
            del module
            handle = library._handle
            del library
            if sys.platform == "win32":
                import _ctypes
                _ctypes.FreeLibrary(handle)
            else:
                import _ctypes
                _ctypes.dlclose(handle)
            return identity, state

        for row in receipt["artifacts"]:
            stem = row["stem"]
            library = out / "modules" / row["library"]
            assert digest(library) == row["identity"]["sha256"]
            objects = []
            for name in (stem, stem + ".table"):
                obj = root / (name + ".o")
                run([compiler, "--driver-mode=gcc", "-O2", "-c", "-Wno-override-module",
                     reference_ir / (name + ".ll"), "-o", obj])
                objects.append(obj)
            ref_lib = root / (stem + suffix)
            flags = ["-nostdlib", "-Wl,/noentry", "-Wl,/timestamp:0"] if sys.platform == "win32" else []
            run([compiler, "--driver-mode=gcc", "-shared", "-fuse-ld=lld", "-o", ref_lib,
                 *objects, *flags])
            actual = execute(library)
            assert actual == execute(ref_lib)
            assert actual[1][1] == 7 and actual[1][2] == 3 and actual[1][3] == 0x3000
        published = {p.name: digest(p) for p in (out / "modules").iterdir()}
        denied = subprocess.run([str(x) for x in command], capture_output=True)
        assert denied.returncode != 0 and published == {p.name: digest(p) for p in (out / "modules").iterdir()}
        (capture / "one.bin").write_bytes(b"\x00" + code[1:])
        bad = root / "bad"
        denied = subprocess.run([str(x) for x in [*command[:-1], bad]], capture_output=True)
        assert denied.returncode != 0 and not bad.exists()
        (capture / "one.bin").write_bytes(before["one.bin"])

        # The real replay handler uses the same builder after a completed
        # stopped guest session. Preseed captured linked text to isolate
        # orchestration from retail IRX loading (covered by the runtime).
        disc = root / "disc"
        disc.mkdir()
        make_vsync_elf(disc / "GAME.ELF", 1)
        (disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:/GAME.ELF;1\n", encoding="ascii")
        auto_out = root / "automatic-aot"
        settings = root / "settings.json"
        config = {"discard_card_writes": True, "runtime": {
            "session_mode": "Full replay", "window": "0", "snapshot": "0",
            "numeric_max_replay_dispatches": "16", "numeric_boot_timeout_seconds": "120",
            "runtime_iop_aot_enabled": "1", "runtime_iop_capture_enabled": "1",
            "runtime_iop_aot": str(auto_out / "modules"), "runtime_iop_capture": str(capture)}}
        settings.write_text(json.dumps(config), encoding="utf-8")
        session = root / "bootstrap-session"
        launch = [cli, "run-disc-session", root, disc, recomp, ROOT / "r5900", ROOT / "tools_r5900",
                  compiler, 0, 2, runner, digest(runner), session, settings, 0]
        first = json.loads(run(launch))
        bootstrap = first["iop_bootstrap"]
        assert bootstrap["status"] == "published" and bootstrap["build"]["complete"], bootstrap
        assert json.loads((session / "iop-bootstrap.json").read_text()) == bootstrap
        assert "PS2_IOP_AOT" not in first["session"]["runner_environment"]
        assert "PS2_IOP_AOT_BUILD_OUT" not in first["session"]["runner_environment"]
        launch[12] = root / "warm-session"
        warm = json.loads(run(launch))
        assert "iop_bootstrap" not in warm
        assert Path(warm["session"]["runner_environment"]["PS2_IOP_AOT"]) == auto_out / "modules"
        assert first["session"]["exit_code"] == warm["session"]["exit_code"]
        # Missing captures are a non-fatal bootstrap failure, not a change
        # to the completed guest's result or a partially published library.
        config["runtime"]["runtime_iop_capture"] = str(root / "empty-capture")
        config["runtime"]["runtime_iop_aot"] = str(root / "empty-aot/modules")
        settings.write_text(json.dumps(config), encoding="utf-8")
        launch[12] = root / "empty-session"
        empty = json.loads(run(launch))
        assert empty["iop_bootstrap"]["status"] == "failed"
        assert empty["session"]["exit_code"] == first["session"]["exit_code"]
        assert not (root / "empty-aot/modules").exists()


FIXTURES = {
    "generation": generation,
    "live-discovery": live_discovery,
    "paired-table": paired_table,
    "structural-rewrite": structural_rewrite,
    "patched-discovery": patched_discovery,
    "live-groups": live_groups,
    "initial-preparation": initial_preparation,
    "captured-iop": captured_iop,
}


# CI shards are explicit rather than modulo-based: the longer fixtures run
# on independent hosted runners, and a new fixture must be assigned exactly
# once before CI can pass. Local unsharded coverage remains unchanged.
SHARDS = {
    "generation": ("generation",),
    "initial-preparation": ("initial-preparation",),
    "live-discovery": ("live-discovery",),
    "remaining": ("paired-table", "structural-rewrite", "patched-discovery", "live-groups", "captured-iop"),
}


def main():
    assigned = [name for names in SHARDS.values() for name in names]
    if len(assigned) != len(FIXTURES) or set(assigned) != set(FIXTURES):
        raise ValueError("Native generation CI shards must cover every fixture exactly once")
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("cli", "recomp", "compiler", "runner", "bridge"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=1, choices=range(1, 5),
                        help="Run independent fixtures in separate processes")
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--fixture", choices=tuple(FIXTURES),
                           help="Run one fixture for diagnosis; default runs every fixture")
    selection.add_argument("--shard", choices=tuple(SHARDS),
                           help="Run one independent CI fixture group")
    args = parser.parse_args()
    # Clang's driver mode depends on argv[0]: resolving clang++ to
    # clang silently removes automatic C++ runtime linkage on Linux.
    paths = tuple(getattr(args, name).absolute() if name == "compiler" else getattr(args, name).resolve()
                  for name in ("cli", "recomp", "compiler", "runner", "bridge"))
    if args.fixture:
        started = time.monotonic()
        print(f"START {args.fixture}", flush=True)
        FIXTURES[args.fixture](*paths)
        print(f"PASS {args.fixture} ({time.monotonic() - started:.2f}s)", flush=True)
        return

    # Separate processes isolate Python reference globals, native runner
    # environment and temporary directories. No fixture is skipped after
    # a failure; report each result and fail the integration step.
    def execute(name):
        return subprocess.run([sys.executable, str(Path(__file__).resolve()),
                               *(str(path) for path in paths), "--fixture", name]).returncode

    selected = SHARDS[args.shard] if args.shard else tuple(FIXTURES)
    failed = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        pending = {pool.submit(execute, name): name for name in selected}
        for future in as_completed(pending):
            name = pending[future]
            if future.result() != 0:
                failed.append(name)
    if failed:
        raise SystemExit("Failed native generation fixtures: " + ", ".join(sorted(failed)))
    print(f"Native generation integration ({args.shard or 'all'}): "
          f"{len(selected)}/{len(selected)} fixtures passed", flush=True)


if __name__ == "__main__":
    main()
