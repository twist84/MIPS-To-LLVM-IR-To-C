"""Differential checks for the native configuration and side-effect-free core plan."""
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
from native_launcher_backend import parse_runtime_options
from ps2_launcher_options import (launcher_options, NUMERIC_SETTINGS, DIAGNOSTIC_SETTINGS,
                                  RUNTIME_SETTINGS, parse_hybrid_fields, validate_pad_script)


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0

    def invoke(command, args, expected=None, ok=True):
        nonlocal count
        run = subprocess.run([str(cli), command, *args], capture_output=True,
                             encoding="utf-8", errors="replace")
        assert run.returncode == (0 if ok else 1), (args, run)
        if ok:
            assert json.loads(run.stdout) == expected, (args, run.stdout, expected)
        else:
            assert not run.stdout, run
        count += 1

    def plan(values):
        config = parse_runtime_options(values)
        enabled = lambda key: config[key] == "1"
        numeric = {label: config["numeric_" + key.lower()]
                   for label, (key, _, _) in NUMERIC_SETTINGS.items()}
        diagnostics = {label: config["diagnostic_" + key.lower()]
                       for label, (key, _) in DIAGNOSTIC_SETTINGS.items()}
        runtime = {key: enabled("runtime_" + key) if isinstance(default, bool)
                   else config["runtime_" + key] for key, (_, default, _) in RUNTIME_SETTINGS.items()}
        args, env = launcher_options(config["session_mode"], config["pad_profile"],
                                     enabled("accept_ir"), enabled("window"), enabled("snapshot"),
                                     numeric, resume_on_cache_miss=enabled("cache_miss_resume"),
                                     precompile_all=enabled("precompile_all"),
                                     fast_overlays=enabled("fast_overlays"),
                                     diagnostics=diagnostics, runtime=runtime)
        return {"arguments": args, "environment": env}

    cases = [[], ["session_mode=Automatic", "window=0", "snapshot=1"],
             ["session_mode=Quick probe", "cache_miss_resume=0"],
             ["session_mode=Matched neutral/Cross", "pad_profile=Scripted", "runtime_pad_script=invalid"],
             ["session_mode=Recover translation cache", "accept_ir=1", "runtime_trace_ipu=1"],
             ["pad_profile=Cross replay", "fast_overlays=0", "precompile_all=0"],
             ["pad_profile=Custom", "numeric_ps2_pad0_cross_first_poll=0001",
              "numeric_ps2_pad0_cross_poll_count=120"],
             ["pad_profile=Scripted", "runtime_pad_script=1:2:CROSS+up;200:8:circle"],
             ["numeric_ps2_report_snapshot_ms=0", "numeric_loop_yield_resumes=0",
              "numeric_emit_jobs=32", "runtime_idle_skip=0"],
             ["diagnostic_ps2_watch_word=0x1000", "diagnostic_ps2_trace_store=4096",
              "diagnostic_ps2_trace_v0=0x1000:0x3000"],
             ["diagnostic_ps2_watch_word=0b100", "diagnostic_ps2_trace_store=0o20"],
             ["runtime_trace_ipu=1", "runtime_trace_cdvd=1", "runtime_trace_rpc_reject=1",
              "runtime_trace_iop_threads=1", "runtime_trace_iop_sema_enabled=1",
              "runtime_trace_iop_sema=0", "runtime_trace_rpc_args_enabled=1",
              "runtime_trace_rpc_args=0x80000593"],
             ["runtime_trace_rpc_args=ignored", "runtime_trace_iop_sema=ignored"],
             ["session_mode=Matched neutral/Cross", "runtime_dump_ram_enabled=1"],
             ["session_mode=Quick probe", "runtime_frame_dir_enabled=1"],
             ["runtime_iop_aot=Unicode é=path", "runtime_dump_ram=some path"]]
    for values in cases:
        invoke("runtime-options", values, parse_runtime_options(values))
        invoke("session-core", values, plan(values))

    for values in [["unknown=1"], ["window=2"], ["window=1", "window=0"],
                   ["window"], ["session_mode=invalid"], ["pad_profile=invalid"],
                   ["runtime_pad_script=" + "a" * 8193], ["runtime_pad_script=abc\txyz"]]:
        try:
            parse_runtime_options(values)
        except ValueError:
            invoke("runtime-options", values, ok=False)
        else:
            raise AssertionError(values)
    for values in [["numeric_expansion_passes=65"], ["numeric_emit_jobs=0"],
                   ["numeric_ps2_report_snapshot_ms=60001"], ["numeric_max_replay_dispatches=4294967296"],
                   ["numeric_sif_poll_limit=-1"], ["pad_profile=Custom", "numeric_ps2_pad0_cross_first_poll="],
                   ["pad_profile=Scripted", "runtime_pad_script=1:601:cross"],
                   ["diagnostic_ps2_watch_word=3"], ["diagnostic_ps2_trace_v0=0x1000:0x3004"],
                   ["runtime_trace_rpc_args_enabled=1", "runtime_trace_rpc_args=4294967296"]]:
        try:
            plan(values)
        except ValueError:
            invoke("session-core", values, ok=False)
        else:
            raise AssertionError(values)
    for values in [["unpatched_orc=1"], ["runtime_iop_aot_enabled=1"],
                   ["runtime_dump_ram_enabled=1"], ["runtime_frame_dir_enabled=1"],
                   ["runtime_iop_verify=1"], ["runtime_iop_capture_enabled=1"]]:
        invoke("session-core", values, ok=False)

    for value in ["", "2, 100,4294967295", "0002", "2,2", "3,2", "1",
                  "4294967296", "2,", "2.0", ",".join(map(str, range(2, 67)))]:
        try:
            expected = parse_hybrid_fields(value)
        except ValueError:
            invoke("toggle-fields", [value], ok=False)
        else:
            invoke("toggle-fields", [value], expected)
    for value in ["1:2:CROSS", "1:2:up+left;;200:8:cross,", "", "0:1:cross", "1:601:cross",
                  "1:1:unknown", "1:1:cross+", "1234567890:1:cross"]:
        try:
            expected = validate_pad_script(value)
        except ValueError:
            invoke("pad-script", [value], ok=False)
        else:
            invoke("pad-script", [value], {"script": expected})
    print(f"native configuration/core planning differential: {count} cases passed")


if __name__ == "__main__":
    main()
