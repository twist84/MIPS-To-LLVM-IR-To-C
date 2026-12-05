"""Real ELF lowering and dispatch through the source-bound native generation."""
import hashlib
import json
import os
import shutil
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools_r5900"), str(ROOT / "tests_r5900/tools")]
from test_recomp_discovery_cache import make_elf
from test_game_runner import make_call_elf
import run_game
import shared_ee_ir


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    cli, recomp = (Path(p).resolve() for p in sys.argv[1:3])
    compiler = Path(sys.argv[3]).absolute()
    runner = Path(sys.argv[4]).resolve()
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"

    def run(args):
        return subprocess.run([str(a) for a in args], check=True, capture_output=True,
                              encoding="utf-8", errors="replace", timeout=300).stdout

    with tempfile.TemporaryDirectory(prefix="native-generation-") as temp:
        root = Path(temp).resolve()
        elf = root / "fixture.elf"
        make_elf(elf)
        image = bytearray(elf.read_bytes())
        for offset, word in ((0x108, 0x03e08021), (0x10c, 0x0c040010),
                             (0x110, 0x24840001), (0x114, 0x00441021),
                             (0x118, 0x0200f821), (0x11c, 0x03e00008),
                             (0x120, 0x24420001)):
            struct.pack_into("<I", image, offset, word)
        elf.write_bytes(image)
        work = root / "ee"
        ir = work / "ir"
        run([recomp, elf, ir])
        meta = ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(meta, elf)
        metadata = json.loads(meta.read_text(encoding="utf-8"))
        hashes = {fn["ir_path"]: digest(ir / fn["ir_path"]) for fn in metadata["functions"]}
        shared_ee_ir.publish(meta, run_game.ir_generation_inputs(elf, source), hashes)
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
        assert session_receipt["exit_code"] == direct_run.returncode
        assert session_receipt["report"]["sha256"] == digest(session / "runner-report.json")
        assert session_receipt["log_sha256"] == digest(session / "runner.log")
        actual = json.loads((session / "runner-report.json").read_text())
        expected = json.loads(report.read_text())
        for key in ("entry_pc", "final_pc", "dispatches", "exit_reason", "dispatch_status",
                    "guest_instruction_attempts", "gpr_lo", "history"):
            assert actual[key] == expected[key], key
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
        shared_ee_ir.publish(miss_meta, run_game.ir_generation_inputs(caller, source), before_hashes)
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
        link_miss(replacement, ok=False)
        stage_call(stage, "0x00100030", ok=False)
        assert {p.name: digest(p) for p in miss_ir.iterdir() if p.is_file()} == original_files
    print("source-bound real EE dispatch: 192/192 executions; exact cross-profile transcripts")
    print("native cache-miss staging: exact Python append parity; baseline unchanged")


if __name__ == "__main__":
    main()
