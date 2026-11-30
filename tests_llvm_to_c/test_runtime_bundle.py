"""Exercise runtime-captured IOP code in the actual EE/IOP/VU1 runner."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

build, iop_build, converter = (Path(arg).resolve() for arg in sys.argv[1:4])
clang = sys.argv[4]
windows = sys.platform == "win32"
exe_suffix = ".exe" if windows else ""
lib_suffix = ".dll" if windows else ".so"
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tests_r5900" / "tools"))
from test_game_runner import make_sif_handshake_elf, make_sif_guest_irx


def run(*args):
    subprocess.run([str(arg) for arg in args], check=True, timeout=900)


def execute(command, env):
    result = subprocess.run([str(arg) for arg in command], capture_output=True,
                            text=True, timeout=240, env=env)
    output = result.stdout + result.stderr
    assert result.returncode in (0, 3, 4), output
    assert "IOP guest published SMFLAG: value=0x00060000" in output, output
    assert "SIF SMFLAG polling stalled" not in output, output
    return result, output


def counters(output):
    match = re.search(r"IOP AOT: modules=(\d+) active=(\d+) entries=(\d+) instructions=(\d+)", output)
    assert match, output
    counts = tuple(int(value) for value in match.groups())
    assert all(value > 0 for value in counts), output
    return counts


with tempfile.TemporaryDirectory(prefix="c23-runtime-bundle-") as temp:
    work = Path(temp)
    elf, irx = work / "fixture.elf", work / "guest.irx"
    make_sif_handshake_elf(elf)
    make_sif_guest_irx(irx)
    iop_capture = work / "iop"
    iop_capture.mkdir()
    env = dict(os.environ)
    for key in ("PS2_IOP_AOT", "PS2_IOP_AOT_CAPTURE", "PS2_VU1_AOT"):
        env.pop(key, None)
    base = [sys.executable, root / "tools_r5900" / "run_game.py", elf,
            "--build-dir", build, "--max-dispatches=48", "--hle-startup",
            "--sif-poll-limit=6", "--iop-quantum=64", "--iop-irx", irx,
            "--memcard-discard-writes", "--emit-opt=2", "--trace"]
    native_work = work / "native-ee"
    baseline_report = work / "interpreter.json"
    baseline, _ = execute(base + ["--work-dir", native_work, "--report", baseline_report],
                          dict(env, PS2_IOP_AOT_CAPTURE=str(iop_capture)))
    assert list(iop_capture.glob("*.bin")) and list(iop_capture.glob("*.json"))
    original = {p.name: p.read_bytes() for p in iop_capture.iterdir()}
    expected = json.loads(baseline_report.read_text())
    assert expected["gpr_lo"][16] == 0x60000

    # Native LLVM AOT provides a second independent execution reference.
    native_iop = work / "native-iop"
    run(sys.executable, root / "tools_r5900" / "build_iop_aot.py",
        "--build-dir", iop_build, "--capture", iop_capture,
        "--out", native_iop, "--clang", clang, "--opt", "2", "--jobs", "2")
    native_report = work / "native-aot.json"
    native, native_output = execute(base + ["--work-dir", native_work, "--no-recompile",
                                             "--report", native_report],
                                    dict(env, PS2_IOP_AOT=str(native_iop / "modules")))
    native_counts = counters(native_output)

    vu1_capture = work / "vu1"
    run(build / ("ee_vu1_aot_fixture" + exe_suffix), "capture", vu1_capture)
    bundle = work / "bundle"
    run(sys.executable, root / "tools_r5900" / "prepare_c23_aot.py", elf,
        "--iop-build", iop_build, "--vu1-build", build,
        "--iop-capture", iop_capture, "--vu1-capture", vu1_capture,
        "--out", bundle, "--llvm-to-c", converter, "--clang", clang, "--jobs", "2")
    assert original == {p.name: p.read_bytes() for p in iop_capture.iterdir()}
    assert (bundle / ("ee_game_runner" + exe_suffix)).is_file()
    assert list((bundle / "iop" / "modules").glob("*" + lib_suffix))
    report = work / "report.json"
    c23_work = work / "ee"
    flags = ["--llvm-to-c", converter, "--clang", clang, "--c23-aot-bundle", bundle]
    command = base + ["--work-dir", c23_work, "--report", report, *flags]
    result, output = execute(command, env)
    assert "EE backend=c23" in output, output
    assert "VU1 AOT: 3 native programs loaded" in output, output
    assert counters(output) == native_counts
    actual = json.loads(report.read_text())
    native_state = json.loads(native_report.read_text())
    for field in ("final_pc", "dispatches", "exit_reason", "dispatch_status",
                  "guest_instruction_attempts", "gpr_lo"):
        assert actual[field] == native_state[field], field
    assert actual["gpr_lo"][16] == expected["gpr_lo"][16] == 0x60000
    assert result.returncode == native.returncode == baseline.returncode

    # The boot wrapper forwards the selected backend during both expansion
    # and the final traced replay. SMFLAG diagnostics require that final trace.
    session = work / "session"
    session_report = session / "probe.json"
    boot = [sys.executable, root / "tools_r5900" / "run_boot_session.py", elf,
            "--build-dir", build, "--work-dir", c23_work, "--session-dir", session,
            "--report", session_report, "--no-recompile",
            "--no-iop-catalog", "--replay-provenance", "--expansion-passes=1",
            "--expansion-per-pass=1", "--max-dispatches=48", "--hle-startup",
            "--sif-poll-limit=6", "--iop-quantum=64", "--iop-irx", irx,
            "--memcard-discard-writes", "--emit-opt=2", *flags]
    # The wrapper emits summaries to stdout and spools guest output to
    # separate logs. Do not use execute(), which expects a direct guest trace.
    boot_result = subprocess.run([str(arg) for arg in boot], capture_output=True,
                                 text=True, timeout=240, env=env)
    summary = boot_result.stdout + boot_result.stderr
    assert boot_result.returncode == result.returncode, summary
    assert "Final traced replay:" in summary, summary
    expansion_log = (session / "expansion.log").read_text(encoding="utf-8")
    final_log = (session / "boot.log").read_text(encoding="utf-8")
    for guest_log in (expansion_log, final_log):
        assert "EE backend=c23" in guest_log, guest_log
        assert "VU1 AOT: 3 native programs loaded" in guest_log, guest_log
        assert "SIF SMFLAG polling stalled" not in guest_log, guest_log
        counters(guest_log)
    assert "IOP guest published SMFLAG: value=0x00060000" in final_log, final_log
    assert counters(final_log) == native_counts, final_log
    session_state = json.loads(session_report.read_text())
    for field in ("final_pc", "dispatches", "exit_reason", "dispatch_status",
                  "guest_instruction_attempts", "gpr_lo"):
        assert session_state[field] == actual[field], field
    provenance = json.loads((session / "replay-provenance.json").read_text())
    assert provenance["ee_backend"] == "c23"
    assert provenance["converter_sha256"] == hashlib.sha256(converter.read_bytes()).hexdigest()
    assert provenance["c23_aot_bundle_sha256"] == hashlib.sha256(
        (bundle / "bundle.json").read_bytes()).hexdigest()
    assert not (c23_work / "objects").exists()
    assert not (c23_work / "translation-cache.json").exists()

    library = next((bundle / "iop" / "modules").glob("*" + lib_suffix))
    library.write_bytes(b"tampered")
    failed = subprocess.run([str(arg) for arg in command], capture_output=True, text=True, env=env)
    assert failed.returncode == 1 and "artifact inventory mismatch" in failed.stderr
    print(f"C23 runtime bundle: IOP modules/active/entries/instructions={native_counts}; "
          "native AOT parity, interpreter rendezvous, boot forwarding and refusal PASS")
