"""Shared headless validation for Python and native PS2 launcher options."""

import os
import sys
from pathlib import Path
from ps2_direct_options import TOOL_OPTIONS
from r5900_layout import game_directory, game_runtime_dir
from resolve_ps2_boot import resolve_boot_elf

ROOT = Path(__file__).resolve().parents[1]

SESSION_MODES = {
    "Full replay": "--full",
    "Automatic": None,
    "Quick probe": "--quick",
    "Matched neutral/Cross": "--matched",
    "Recover translation cache": "--recover-cache",
}
PAD_PROFILES = {"Neutral": "--neutral", "Cross replay": "--cross", "Custom": None, "Scripted": None}
NUMERIC_SETTINGS = {
    "Cross first poll": ("PS2_PAD0_CROSS_FIRST_POLL", 1, 0xFFFFFFFF),
    "Cross poll count": ("PS2_PAD0_CROSS_POLL_COUNT", 1, 120),
    "Expansion dispatch limit": ("MAX_EXPANSION_DISPATCHES", 1, 0xFFFFFFFF),
    "Replay dispatch limit": ("MAX_REPLAY_DISPATCHES", 1, 0xFFFFFFFF),
    "Timeout (seconds)": ("BOOT_TIMEOUT_SECONDS", 1, None),
    "Expansion passes": ("EXPANSION_PASSES", 1, 64),
    "Functions per expansion": ("EXPANSION_PER_PASS", 1, 1024),
    "Compile jobs": ("EMIT_JOBS", 1, None),
    "SIF poll limit": ("SIF_POLL_LIMIT", 1, 0xFFFFFFFF),
    "Loop watchdog resumes": ("LOOP_YIELD_RESUMES", 0, 0xFFFFFFFF),
    "Trace every N dispatches": ("PS2_DISPATCH_TRACE_EVERY", 1, 0xFFFFFFFF),
    "Report snapshot interval (ms)": ("PS2_REPORT_SNAPSHOT_MS", 0, 60000),
}
COMMAND_TOOLS = ("Boot session", "Game runner (Python)", "Native runner")

def parse_hybrid_fields(value):
    if not value.strip():
        return []
    parts = [part.strip() for part in value.split(",")]
    if any(not part.isascii() or not part.isdecimal() for part in parts):
        raise ValueError("Toggle fields must be comma-separated whole numbers.")
    fields = [int(part) for part in parts]
    if (len(fields) > 64 or any(not 2 <= field <= 0xffffffff for field in fields)
            or fields != sorted(set(fields))):
        raise ValueError("Toggle fields must be strictly increasing, from 2 to 4294967295 (maximum 64).")
    return fields


def configure_unpatched_jit(env, bridge, mode, window, resume, overlays):
    if mode != "Full replay" or not window or not resume or not overlays:
        raise ValueError("Unpatched ORC JIT requires Full replay, game window and live cache-miss resume with fast overlays.")
    bridge = Path(bridge).expanduser().resolve(strict=True)
    if not bridge.is_file():
        raise ValueError("Choose an existing native ORC bridge.")
    env.update(PS2_EE_JIT_LIBRARY=str(bridge), PS2_EE_DIRECT_DISPATCH="1",
               PS2_SKIP_HEADLESS_EXPANSION="1")


DIAGNOSTIC_SETTINGS = {
    "Watch guest word": ("PS2_WATCH_WORD", "word"),
    "Trace guest stores": ("PS2_TRACE_STORE", "word"),
    "Trace V0 writes": ("PS2_TRACE_V0", "range"),
}

 
RUNTIME_SETTINGS = {
    "idle_skip": ("PS2_IDLE_SKIP", True, "Accelerate idle polling loops"),
    "pad_script": ("PS2_PAD0_SCRIPT", "200:8:cross", "Pad script"),
    "iop_aot": ("PS2_IOP_AOT", str(ROOT / "generated" / "iop" / "aot" / "modules"), "IOP AOT library or directory"),
    "iop_capture": ("PS2_IOP_AOT_CAPTURE", str(ROOT / "generated" / "iop" / "capture"), "Capture linked IRX modules"),
    "iop_verify": ("PS2_IOP_AOT_VERIFY", False, "Verify IOP AOT (diagnostic only)"),
    "trace_ipu": ("PS2_TRACE_IPU", False, "Trace IPU"),
    "trace_cdvd": ("PS2_TRACE_CDVD", False, "Trace CDVD"),
    "trace_rpc_reject": ("PS2_TRACE_RPC_REJECT", False, "Trace rejected RPC commands"),
    "trace_iop_threads": ("PS2_TRACE_IOP_THREADS", False, "Dump IOP threads at exit"),
    "trace_iop_sema": ("PS2_TRACE_IOP_SEMA", "128", "IOP semaphore trace limit"),
    "trace_rpc_args": ("PS2_TRACE_RPC_ARGS", "0x80000593", "Trace RPC server ID"),
    "frame_dir": ("PS2_FRAME_DUMP", str(ROOT / "runtime" / "frames"), "Frame dump directory"),
    "frame_interval": (None, "60", "Frame dump interval (fields)"),
    "dump_ram": ("PS2_DUMP_RAM", str(ROOT / "runtime" / "ee-ram.bin"), "EE RAM dump file"),
}

# A populated value is not an opt-in. These switches are persisted separately
# from the parameters so a fresh install never starts tracing or writing files.
RUNTIME_GATED_FIELDS = (
    "iop_aot", "iop_capture", "trace_iop_sema", "trace_rpc_args",
    "frame_dir", "dump_ram",
)
RUNTIME_SETTINGS.update({
    f"{key}_enabled": (None, False, RUNTIME_SETTINGS[key][2])
    for key in RUNTIME_GATED_FIELDS
})

PAD_BUTTONS = frozenset(
    "select l3 r3 start up right down left l2 r2 l1 r1 triangle circle cross square".split()
)


def validate_pad_script(raw):
    steps = [step for step in raw.replace(";", ",").split(",") if step]
    if not 1 <= len(steps) <= 256:
        raise ValueError("Pad script requires 1–256 steps.")
    for step in steps:
        parts = step.split(":")
        if len(parts) != 3:
            raise ValueError("Pad script: expected FIRST:HOLD:BUTTON[+BUTTON].")
        first, hold, buttons = parts
        if (not first.isascii() or not first.isdecimal() or len(first) > 9 or
                not hold.isascii() or not hold.isdecimal() or len(hold) > 9 or
                int(first) < 1 or not 1 <= int(hold) <= 600 or
                any(button.lower() not in PAD_BUTTONS for button in buttons.split("+"))):
            raise ValueError(f"Invalid pad script step: {step}")
    return ",".join(steps)


def runtime_overrides(mode, pad, window, snapshot, values):
    """Translate persisted runtime controls into explicit, per-launch environment."""
    if mode == "Recover translation cache":
        return {}
    values = {**{key: default for key, (_, default, _) in RUNTIME_SETTINGS.items()}, **values}
    env = {"PS2_IDLE_SKIP": str(int(values["idle_skip"]))}
    if mode != "Matched neutral/Cross" and pad == "Scripted":
        env["PS2_PAD0_SCRIPT"] = validate_pad_script(values["pad_script"].strip())
    for key in ("trace_ipu", "trace_cdvd", "trace_rpc_reject", "trace_iop_threads"):
        if values[key]:
            env[RUNTIME_SETTINGS[key][0]] = "1"
    for key, minimum, maximum in (("trace_iop_sema", 0, 0xffffffff),
                                   ("trace_rpc_args", 0, 0xffffffff)):
        if not values[f"{key}_enabled"]:
            continue
        raw = values[key].strip()
        if not raw:
            raise ValueError(f"Enter a value for {RUNTIME_SETTINGS[key][2]}.")
        if raw:
            try:
                number = int(raw, 16 if raw.lower().startswith("0x") else 10)
                if not minimum <= number <= maximum:
                    raise ValueError
            except ValueError:
                raise ValueError(f"{RUNTIME_SETTINGS[key][2]} must be a 32-bit unsigned integer.") from None
            env[RUNTIME_SETTINGS[key][0]] = str(number)
    aot = values["iop_aot"].strip() if values["iop_aot_enabled"] else ""
    if values["iop_aot_enabled"]:
        if not aot:
            raise ValueError("Choose an IOP AOT library or directory.")
        path = Path(aot).expanduser().resolve()
        suffix = ".dll" if os.name == "nt" else ".so"
        capture_enabled = values["iop_capture_enabled"] and mode != "Matched neutral/Cross"
        # Both boxes enabled is the normal first-run workflow. No DLL can
        # exist until the game has captured and linked its IRX modules.
        has_libraries = path.is_file() or (
            path.is_dir() and any(p.is_file() for p in path.glob(f"*{suffix}"))
        )
        if has_libraries:
            env["PS2_IOP_AOT"] = str(path)
        elif capture_enabled and path.name == "modules" and (not path.exists() or path.is_dir()):
            if values["iop_verify"]:
                raise ValueError("Disable IOP AOT verification until the first capture has been compiled.")
            env["PS2_IOP_AOT_BUILD_OUT"] = str(path.parent)
        else:
            raise ValueError("No IOP AOT libraries found. Enable IRX capture and use an OUT/modules directory for the first build.")
    if values["iop_verify"]:
        if "PS2_IOP_AOT" not in env:
            raise ValueError("IOP AOT verification requires an existing AOT library.")
        env["PS2_IOP_AOT_VERIFY"] = "1"
    # Output-producing probes are excluded from matched runs to avoid one
    # replay overwriting the other. Capture is supported in ordinary sessions.
    if mode != "Matched neutral/Cross":
        for key in ("iop_capture", "dump_ram"):
            if not values[f"{key}_enabled"]:
                continue
            raw = values[key].strip()
            if not raw:
                raise ValueError(f"Choose a destination for {RUNTIME_SETTINGS[key][2]}.")
            if raw:
                path = Path(raw).expanduser().resolve()
                if key == "iop_capture":
                    if path.exists() and not path.is_dir():
                        raise ValueError("IRX capture destination must be a directory.")
                elif path.is_dir():
                    raise ValueError("RAM dump requires a file, not a directory.")
                env[RUNTIME_SETTINGS[key][0]] = str(path)
        raw = values["frame_dir"].strip()
        if values["frame_dir_enabled"] and mode in ("Full replay", "Automatic") and (window or snapshot):
            if not raw:
                raise ValueError("Choose a frame dump directory.")
            path = Path(raw).expanduser().resolve()
            if path.exists() and not path.is_dir():
                raise ValueError("Frame dump destination must be a directory.")
            interval = values["frame_interval"].strip()
            if not interval.isascii() or not interval.isdecimal() or not 1 <= int(interval) <= 0xffffffff:
                raise ValueError("Frame dump interval must be 1–4294967295 fields.")
            env["PS2_FRAME_DUMP"] = f"{path}:{int(interval)}"
    return env


def prepare_runtime_outputs(env):
    """Create only the directories requested by enabled output probes."""
    for key in ("PS2_IOP_AOT_CAPTURE", "PS2_FRAME_DUMP", "PS2_DUMP_RAM"):
        if key not in env:
            continue
        path = env[key]
        if key == "PS2_FRAME_DUMP":
            path = path.rsplit(":", 1)[0]
        directory = Path(path)
        if key == "PS2_DUMP_RAM":
            directory = directory.parent
        directory.mkdir(parents=True, exist_ok=True)


def diagnostic_overrides(values):
    """Validate optional read-only native guest diagnostics."""
    result = {}
    for label, (key, kind) in DIAGNOSTIC_SETTINGS.items():
        raw = values.get(label, "").strip()
        if not raw:
            continue
        try:
            if kind == "word":
                address = int(raw, 0)
                if not 0 <= address <= 0xffffffff or (address & 3):
                    raise ValueError
                result[key] = f"0x{address:08x}"
            else:
                first, last = raw.split(":", 1)
                start = int(first, 0)
                end = int(last, 0)
                if (start < 0 or end > 0xffffffff or
                        start > end or end - start > 0x2000 or
                        (start & 3) or (end & 3)):
                    raise ValueError
                result[key] = f"0x{start:08x}:0x{end:08x}"
        except (ValueError, TypeError):
            requirement = (
                "a 4-byte-aligned 32-bit address" if kind == "word" else
                "an aligned START:END range no larger than 0x2000 bytes"
            )
            raise ValueError(f"{label} must be {requirement}.") from None
    return result


def launcher_options(mode, pad, accept_new_ir, window, snapshot, values,
                     resume_on_cache_miss=True, precompile_all=True,
                     fast_overlays=True, diagnostics=None, runtime=None):
    args = []
    mode_flag = SESSION_MODES[mode]
    if mode_flag:
        args.append(mode_flag)
    if mode == "Recover translation cache" and accept_new_ir:
        args.append("--accept-new-ir")
    supports_expansion = mode not in (
        "Matched neutral/Cross", "Recover translation cache"
    )
    if not resume_on_cache_miss and supports_expansion:
        args.append("--replay-after-expand")
    if resume_on_cache_miss and supports_expansion and not fast_overlays:
        args.append("--live-full-relink")
    env = {}
    if supports_expansion:
        env["PRECOMPILE_ALL"] = str(int(precompile_all))
        env.update(diagnostic_overrides(diagnostics or {}))
    if mode in ("Automatic", "Full replay"):
        env["EE_WEBGPU_WINDOW"] = str(int(window))
        env["EE_WEBGPU_SNAPSHOT"] = str(int(snapshot))
    uses_pad_profile = mode not in ("Matched neutral/Cross", "Recover translation cache")
    if uses_pad_profile and PAD_PROFILES[pad]:
        args.append(PAD_PROFILES[pad])

    for label, (key, minimum, maximum) in NUMERIC_SETTINGS.items():
        value = values[label].strip()
        if key.startswith("PS2_PAD0_CROSS_") and not (uses_pad_profile and pad == "Custom"):
            continue
        if not value:
            continue
        if not value.isascii() or not value.isdecimal():
            raise ValueError(f"{label} must be a whole number.")
        number = int(value)
        if number < minimum or (maximum is not None and number > maximum):
            limit = f"{minimum}–{maximum}" if maximum is not None else f"{minimum} or more"
            raise ValueError(f"{label} must be {limit}.")
        env[key] = str(number)
    if uses_pad_profile and pad == "Custom":
        if not all(key in env for key in ("PS2_PAD0_CROSS_FIRST_POLL", "PS2_PAD0_CROSS_POLL_COUNT")):
            raise ValueError("Set both values for the custom Cross pulse.")
    env.update(runtime_overrides(mode, pad, window, snapshot, runtime or {}))
    return args, env



def direct_tool_defaults(disc, numeric):
    """Map the batch launcher's full-replay defaults to each tool's CLI."""
    disc = Path(disc).expanduser()
    work = Path("generated") / "<ELF_ID>" / "ee"
    session = Path("runtime") / "<ELF_ID>"
    try:
        elf = resolve_boot_elf(disc)
        work = game_directory(elf) / "ee"
        session = game_runtime_dir(work)
    except (OSError, ValueError):
        pass
    common = {
        "--disc-folder": str(disc),
        "--report": str(session / "first-boot.json"),
        "--gs-snapshot": str(session / "gs-display.ppm"),
        "--gs-upload-snapshot": str(session / "gs-upload.ppm"),
        "--gs-webgpu-snapshot": str(session / "gs-webgpu.ppm"),
        "--gs-webgpu-window": True,
        "--max-dispatches": numeric["MAX_REPLAY_DISPATCHES"],
        "--loop-budget": "1000000",
        "--loop-yield-resumes": numeric["LOOP_YIELD_RESUMES"],
        "--sif-poll-limit": numeric["SIF_POLL_LIMIT"],
        "--hle-startup": True,
        "--kseg-ram": True,
    }
    try:
        common["elf"] = str(resolve_boot_elf(disc))
    except (OSError, ValueError):
        pass
    python_defaults = {
        **common,
        "--build-dir": "build",
        "--config": "Release",
        "--work-dir": str(work),
        "--emit-jobs": numeric["EMIT_JOBS"] or str(min(32, os.cpu_count() or 8)),
        "--emit-opt": "0",
        "--functions": "all",
        "--timeout-seconds": numeric["BOOT_TIMEOUT_SECONDS"],
    }
    defaults = {
        "Boot session": {
            **python_defaults,
            "--disc-root": str(disc),
            "--expansion-passes": numeric["EXPANSION_PASSES"],
            "--expansion-per-pass": numeric["EXPANSION_PER_PASS"],
            "--replay-after-expand": False,
            "--live-full-relink": False,
            "--ll-progress": True,
        },
        "Game runner (Python)": {
            **python_defaults,
            "--auto-expand": numeric["EXPANSION_PER_PASS"],
            "--replay-after-expand": False,
            "--live-full-relink": False,
            "--trace": True,
        },
        "Native runner": {
            **common,
            "library": str(work / "game-translated.dll"),
            "--trace": True,
        },
    }
    for tool, values in defaults.items():
        for option in TOOL_OPTIONS[tool]["Trace"]:
            if option.kind != "flag":
                values[option.name] = option.default
    return defaults



def direct_command(tool, executable, arguments, help_only=False):
    if tool == "Native runner":
        path = Path(executable).expanduser().resolve()
        if not path.is_file():
            raise ValueError("Choose an existing native runner executable.")
        command = [str(path)]
    else:
        script = "run_boot_session.py" if tool == "Boot session" else "run_game.py"
        command = [sys.executable, str(ROOT / "tools_r5900" / script)]
    if help_only:
        return command + ["--help"]
    # One argument per line keeps Windows paths and whitespace literal.
    return command + arguments


