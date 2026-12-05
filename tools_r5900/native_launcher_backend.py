#!/usr/bin/env python3
"""Thin, headless transport for the native raylib launcher.

Authentication, projection and native patch execution remain in the existing
supervisors. This is not an independent PNACH parser or trust boundary.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time

from ps2_patch_catalogue import (CONSOLIDATED_VIDEO_GROUPS, inspect_catalogue,
                                 preview_selection, incompatible_video_groups)
from ps2_live_group_control import c_live_group_control
from resolve_ps2_boot import resolve_boot_elf
from r5900_layout import WORKSPACE_DIR, game_directory, game_runtime_dir
from ps2_launcher_options import (SESSION_MODES, PAD_PROFILES, NUMERIC_SETTINGS,
                                  DIAGNOSTIC_SETTINGS, RUNTIME_SETTINGS, RUNTIME_GATED_FIELDS,
                                  launcher_options, configure_unpatched_jit, prepare_runtime_outputs,
                                  parse_hybrid_fields, direct_command, direct_tool_defaults, COMMAND_TOOLS)
from ps2_direct_options import TOOL_OPTIONS, tool_arguments


def field(value):
    return str(value).encode("utf-8").hex()


def pack_names(names):
    return "".join(str(len(name.encode("utf-8"))) + ":" + name for name in names)


PATCH_MODES = {
    "Authenticated": "authenticated",
    "Optimized (retained)": "optimized",
    "Hybrid JIT": "hybrid-jit",
    "Sparse AOT": "sparse-aot",
}


NATIVE_RUNTIME_DEFAULTS = {
    "session_mode": "Full replay",
    "pad_profile": "Neutral",
    "unpatched_orc": "0",
    "window": "1",
    "snapshot": "1",
    "accept_ir": "0",
    "cache_miss_resume": "1",
    "precompile_all": "1",
    "fast_overlays": "1",
    "runtime_idle_skip": "1",
    "numeric_ps2_pad0_cross_first_poll": "200",
    "numeric_ps2_pad0_cross_poll_count": "8",
    "runtime_pad_script": "200:8:cross",
    "numeric_max_expansion_dispatches": "4294967295",
    "numeric_max_replay_dispatches": "4294967295",
    "numeric_boot_timeout_seconds": "86400",
    "numeric_expansion_passes": "8",
    "numeric_expansion_per_pass": "128",
    "numeric_emit_jobs": "",
    "numeric_sif_poll_limit": "2048",
    "numeric_loop_yield_resumes": "16",
    "runtime_iop_aot_enabled": "0",
    "runtime_iop_aot": "generated/iop/aot/modules",
    "runtime_iop_capture_enabled": "0",
    "runtime_iop_capture": "generated/iop/capture",
    "runtime_iop_verify": "0",
    "runtime_trace_ipu": "0",
    "runtime_trace_cdvd": "0",
    "runtime_trace_rpc_reject": "0",
    "runtime_trace_iop_threads": "0",
    "runtime_trace_iop_sema_enabled": "0",
    "runtime_trace_iop_sema": "128",
    "runtime_trace_rpc_args_enabled": "0",
    "runtime_trace_rpc_args": "0x80000593",
    "runtime_frame_dir_enabled": "0",
    "runtime_frame_dir": "runtime/frames",
    "runtime_frame_interval": "60",
    "runtime_dump_ram_enabled": "0",
    "runtime_dump_ram": "runtime/ee-ram.bin",
    "numeric_ps2_dispatch_trace_every": "1024",
    "numeric_ps2_report_snapshot_ms": "2000",
    "diagnostic_ps2_watch_word": "",
    "diagnostic_ps2_trace_store": "",
    "diagnostic_ps2_trace_v0": "",
    "hybrid_toggle": "",
    "hybrid_data_toggle": "",
}
NATIVE_RUNTIME_TOGGLES = frozenset((
    "unpatched_orc",
    "window",
    "snapshot",
    "accept_ir",
    "cache_miss_resume",
    "precompile_all",
    "fast_overlays",
    "runtime_idle_skip",
    "runtime_iop_aot_enabled",
    "runtime_iop_capture_enabled",
    "runtime_iop_verify",
    "runtime_trace_ipu",
    "runtime_trace_cdvd",
    "runtime_trace_rpc_reject",
    "runtime_trace_iop_threads",
    "runtime_trace_iop_sema_enabled",
    "runtime_trace_rpc_args_enabled",
    "runtime_frame_dir_enabled",
    "runtime_dump_ram_enabled",
))


def parse_runtime_options(options):
    result = dict(NATIVE_RUNTIME_DEFAULTS)
    seen = set()
    for option in options:
        key, separator, value = option.partition("=")
        if (not separator or key not in result or key in seen or
                len(value.encode("utf-8")) > 8192 or
                any(ord(ch) < 32 or ord(ch) == 127 for ch in value) or
                (key in NATIVE_RUNTIME_TOGGLES and value not in ("0", "1"))):
            raise ValueError("Invalid native runtime option: " + key)
        seen.add(key)
        result[key] = value
    if result["session_mode"] not in SESSION_MODES or result["pad_profile"] not in PAD_PROFILES:
        raise ValueError("Invalid native session or input profile")
    return result


def migrate_runtime_options(saved, values):
    numeric = saved.get("numeric")
    diagnostics = saved.get("diagnostics")
    legacy_names = {"session_mode": "mode", "pad_profile": "pad"}
    for key in NATIVE_RUNTIME_DEFAULTS:
        if key == "unpatched_orc":
            values[key] = str(int(saved.get("patch_launch_mode") == "Unpatched (ORC JIT)"))
            continue
        if key.startswith("numeric_"):
            env_key = key[8:].upper()
            raw = numeric.get(env_key) if isinstance(numeric, dict) else None
            if raw is None and env_key in ("MAX_EXPANSION_DISPATCHES", "MAX_REPLAY_DISPATCHES"):
                raw = numeric.get("MAX_DISPATCHES") if isinstance(numeric, dict) else None
        elif key.startswith("diagnostic_"):
            label = next((label for label, (env_key, _) in DIAGNOSTIC_SETTINGS.items()
                          if env_key.lower() == key[11:]), None)
            raw = diagnostics.get(label) if isinstance(diagnostics, dict) else None
        elif key.startswith("runtime_"):
            old = key[8:]
            raw = saved.get(old)
            if old.endswith("_enabled") and raw is None and old[:-8] in RUNTIME_GATED_FIELDS:
                previous = saved.get(old[:-8])
                raw = isinstance(previous, str) and bool(previous.strip())
        else:
            raw = saved.get(legacy_names.get(key, key))
        if key in NATIVE_RUNTIME_TOGGLES:
            if type(raw) is bool:
                values[key] = str(int(raw))
        elif isinstance(raw, str) and len(raw.encode("utf-8")) <= 8192 and not any(
                ord(ch) < 32 or ord(ch) == 127 for ch in raw):
            if key == "session_mode" and raw not in SESSION_MODES:
                continue
            if key == "pad_profile" and raw not in PAD_PROFILES:
                continue
            values[key] = raw


def unpatched_command(args, disc, elf, env):
    values = parse_runtime_options(args.runtime_option)
    mode, pad = values["session_mode"], values["pad_profile"]
    enabled = lambda key: values[key] == "1"
    runtime = {key: (enabled("runtime_" + key) if isinstance(default, bool) else values["runtime_" + key])
               for key, (_, default, _) in RUNTIME_SETTINGS.items()}
    game = game_directory(elf)
    canonical_paths = {
        "iop_aot": game / "iop" / "aot" / "modules",
        "iop_capture": game / "iop" / "capture",
        "frame_dir": game_runtime_dir(game / "ee") / "frames",
        "dump_ram": game_runtime_dir(game / "ee") / "ee-ram.bin",
    }
    for key, path in canonical_paths.items():
        if runtime[key] in (NATIVE_RUNTIME_DEFAULTS["runtime_" + key], RUNTIME_SETTINGS[key][1]):
            runtime[key] = str(path)
    numeric = {label: values["numeric_" + key.lower()]
               for label, (key, _, _) in NUMERIC_SETTINGS.items()}
    diagnostics = {label: values["diagnostic_" + key.lower()]
                   for label, (key, _) in DIAGNOSTIC_SETTINGS.items()}
    flags, overrides = launcher_options(
        mode, pad, enabled("accept_ir"), enabled("window"), enabled("snapshot"), numeric,
        resume_on_cache_miss=enabled("cache_miss_resume"), precompile_all=enabled("precompile_all"),
        fast_overlays=enabled("fast_overlays"), diagnostics=diagnostics, runtime=runtime)
    if enabled("unpatched_orc"):
        if args.bridge is None:
            raise ValueError("Unpatched ORC JIT requires a native bridge")
        configure_unpatched_jit(overrides, args.bridge, mode, enabled("window"),
                                enabled("cache_miss_resume"), enabled("fast_overlays"))
    if args.parent_hwnd is not None and (not enabled("window") or mode not in ("Full replay", "Automatic")):
        raise ValueError("Embedded viewport requires a graphical session")
    for key, _, _ in NUMERIC_SETTINGS.values():
        env.pop(key, None)
    for key in ("MAX_DISPATCHES", "PRECOMPILE_ALL"):
        env.pop(key, None)
    prepare_runtime_outputs(overrides)
    env.update(overrides, PS2_DISC_ROOT=str(disc), PS2_SPEED_PERCENT=args.speed)
    return ["cmd.exe", "/d", "/c", r"scripts_r5900\run_ps2_game.bat", *flags]


DIRECT_NUMERIC_DEFAULTS = {
    "MAX_REPLAY_DISPATCHES": "6000000",
    "BOOT_TIMEOUT_SECONDS": "600",
    "EXPANSION_PASSES": "8",
    "EXPANSION_PER_PASS": "128",
    "EMIT_JOBS": "",
    "SIF_POLL_LIMIT": "2048",
    "LOOP_YIELD_RESUMES": "16",
}


def direct_defaults(disc, tool):
    defaults = direct_tool_defaults(disc, DIRECT_NUMERIC_DEFAULTS)
    return tool_arguments(tool, defaults[tool], "")


def direct_option_records(tool):
    yield "MIPS_DIRECT_OPTIONS_V1"
    for group, options in TOOL_OPTIONS[tool].items():
        for option in options:
            yield pack_names((group, option.name, option.kind, option.default,
                              option.help, pack_names(option.choices)))


def direct_transport(arguments):
    yield "MIPS_DIRECT_ARGV_V1"
    for arg in arguments:
        if any(ord(ch) < 32 or ord(ch) == 127 for ch in arg):
            raise ValueError("Direct arguments must not contain control characters")
        yield field(arg)
    yield "END"


def migrate_direct_options(saved, values):
    tool = saved.get("tool")
    if tool in COMMAND_TOOLS:
        values["direct_tool"] = str(COMMAND_TOOLS.index(tool))
    raw_tools = saved.get("tool_options")
    if not isinstance(raw_tools, dict):
        raw_tools = {}
    extra = saved.get("arguments")
    if not raw_tools and not isinstance(extra, str):
        return
    try:
        defaults = direct_tool_defaults(Path(values.get("disc", "PS2_GAME")), DIRECT_NUMERIC_DEFAULTS)
        for index, name in enumerate(COMMAND_TOOLS):
            raw = raw_tools.get(name)
            if not isinstance(raw, dict):
                if name != tool or not isinstance(extra, str) or not extra.strip():
                    continue
                raw = {"extra": extra}
                # Old manual argv already contains its own positionals.
                for group in TOOL_OPTIONS[name].values():
                    for option in group:
                        raw[option.name] = False if option.kind == "flag" else ""
            typed = {option.name: raw[option.name]
                     for group in TOOL_OPTIONS[name].values() for option in group
                     if type(raw.get(option.name)) is (bool if option.kind == "flag" else str)}
            additional = raw.get("extra", "")
            if not isinstance(additional, str):
                additional = ""
            argv = tool_arguments(name, {**defaults[name], **typed}, additional)
            list(direct_transport(argv))
            packed = pack_names(argv)
            if len(argv) <= 256 and len(packed.encode("utf-8")) <= 8192:
                values["direct_argv_" + str(index)] = packed
    except (OSError, ValueError, TypeError, KeyError):
        values["migration_note"] = "Some saved Direct arguments could not be migrated."


def catalogue_lines(catalogue):
    boot_groups = {group.name for group in catalogue.patch.groups
                   if any(write.timing == 0 for write in group.writes)}
    yield "MIPS_PATCH_CATALOGUE_V3"
    yield catalogue.key
    for row in catalogue.groups:
        meta = row["metadata"]
        name = row["name"]
        if any(ord(ch) < 32 or ord(ch) == 127 for ch in name):
            raise ValueError("unsupported control character in patch group name")
        description = "".join(ch if ord(ch) >= 32 and ord(ch) != 127 else " "
                              for ch in meta.get("description", ""))
        yield "\t".join((field(name), row["kind"], str(row["write_count"]),
                         meta.get("gsaspectratio", ""), field(description),
                         str(int(name in boot_groups)), field(pack_names(incompatible_video_groups(name))),
                         str(int(row["kind"] == "mixed" or name in CONSOLIDATED_VIDEO_GROUPS))))
    yield "END"


def legacy_settings_lines(saved):
    """Migrate only the settings the native frontend can represent."""
    if not isinstance(saved, dict):
        raise ValueError("Legacy settings are not an object")
    values = {}
    for key, old in (("disc", "disc"), ("patch", "patch_directory"),
                     ("runner", "executable"), ("bridge", "hybrid_bridge"), ("card", "card")):
        value = saved.get(old)
        if isinstance(value, str) and len(value.encode("utf-8")) <= 8192 and not any(
                ord(ch) < 32 or ord(ch) == 127 for ch in value):
            values[key] = value
    aspect = saved.get("display_aspect")
    if isinstance(aspect, str):
        values["aspect"] = {"4:3 (PS2)": "4:3", "Native pixels": "native"}.get(aspect, aspect)
    scale = saved.get("resolution_scale")
    if scale in ("1x", "2x", "3x", "4x"):
        values["scale"] = scale[0]
    values["upscale"] = str(int(saved.get("texture_upscale") == "2x (Scale2x)"))
    deinterlace = ("Automatic", "Off", "Weave (TFF)", "Weave (BFF)", "Bob (TFF)",
                   "Bob (BFF)", "Blend (TFF)", "Blend (BFF)", "Adaptive (TFF)", "Adaptive (BFF)")
    if saved.get("deinterlace") in deinterlace:
        values["deinterlace"] = str(deinterlace.index(saved["deinterlace"]))
    speed = saved.get("speed")
    if speed in ("50%", "100%", "150%", "200%", "Unlimited"):
        values["speed"] = "0" if speed == "Unlimited" else speed[:-1]
    budget = saved.get("hybrid_discovery")
    if isinstance(budget, str) and budget.isascii() and budget.isdecimal() and 0 <= int(budget) <= 128:
        values["discovery"] = budget
    values["idle_skip"] = str(int(saved.get("hybrid_idle", True) is True))
    values["embed"] = str(int(saved.get("embed_game_window", True) is True))
    # Preserve the exact authenticated selection and its launch mode.
    legacy_mode = saved.get("patch_launch_mode")
    mode = PATCH_MODES.get(legacy_mode) if isinstance(legacy_mode, str) else None
    if mode:
        values["patch_mode"] = mode
        values["prepare_missing"] = str(int(saved.get("patch_prepare_missing") is True))
        try:
            from ps2_patch_catalogue import sanitize_selections
            catalogue = inspect_catalogue(resolve_boot_elf(Path(values.get("disc", "PS2_GAME"))),
                                          Path(values.get("patch", "runtime/patches")))
            if catalogue:
                selection = sanitize_selections(saved.get("patch_preview_selections")).get(catalogue.key, [])
                if selection:
                    ordered = preview_selection(catalogue, selection)["groups"]
                    packed = pack_names(ordered)
                    if len(packed.encode("utf-8")) > 8192:
                        raise ValueError("Selection exceeds settings limit")
                    values.update(patch_key=catalogue.key, patch_groups=packed)
        except (OSError, ValueError, KeyError, TypeError):
            values["migration_note"] = "Previous patch selection could not be verified."
    migrate_runtime_options(saved, values)
    migrate_direct_options(saved, values)
    yield "MIPS_LAUNCHER_SETTINGS_V1"
    for key, value in values.items():
        yield key + "\t" + field(value)
    yield "END"


def patched_command(args, catalogue, disc, env):
    selected = preview_selection(catalogue, args.group)
    if selected["aspect"]:
        env["EE_WEBGPU_ASPECT"] = selected["aspect"]
    command = [sys.executable, str(WORKSPACE_DIR / "tools_r5900/launch_ps2_gui_patch.py"),
               "--disc-folder", str(disc), "--patch-dir", str(args.patch_dir.resolve()),
               "--catalogue-key", args.catalogue_key, "--mode", args.patch_mode,
               "--runner", str(args.runner.resolve())]
    if args.patch_mode == "hybrid-jit":
        if not args.bridge:
            raise ValueError("Hybrid JIT requires a native ORC bridge")
        command += ["--bridge", str(args.bridge.resolve(strict=True)),
                    "--discover-misses", str(args.discover_misses)]
    if args.patch_mode in ("hybrid-jit", "sparse-aot") and args.idle_skip == "1":
        command.append("--idle-skip")
    if args.prepare_missing:
        if args.patch_mode != "authenticated":
            raise ValueError("Only Authenticated mode prepares missing full pairs")
        command.append("--prepare-missing")
    toggle_fields = parse_hybrid_fields(getattr(args, "toggle_fields", ""))
    data_toggle_fields = parse_hybrid_fields(getattr(args, "data_toggle_fields", ""))
    if toggle_fields or data_toggle_fields:
        if args.patch_mode not in ("hybrid-jit", "sparse-aot"):
            raise ValueError("Scheduled toggles require a hybrid launch mode")
        for field_number in toggle_fields:
            command += ["--toggle-field", str(field_number)]
        for field_number in data_toggle_fields:
            command += ["--data-toggle-field", str(field_number)]
    if getattr(args, "live_session", None):
        if (args.patch_mode not in ("hybrid-jit", "sparse-aot") or args.discover_misses or
                toggle_fields or data_toggle_fields or
                any(row["name"] in selected["groups"] and
                    (row["kind"] == "mixed" or row["name"] in CONSOLIDATED_VIDEO_GROUPS)
                    for row in catalogue.groups)):
            raise ValueError("Live controls require isolated, non-structural groups and zero discovery")
        root = args.live_session.absolute()
        folder = root / "control"
        if (root.resolve(strict=True) != root or folder.resolve(strict=True) != folder or
                not folder.is_dir() or any(folder.iterdir()) or set(root.iterdir()) != {folder}):
            raise ValueError("Live control requires a fresh session directory")
        command += ["--live-control-kind", "groups", "--live-control-dir", str(folder)]
    command.extend("--group=" + name for name in selected["groups"])
    if args.memcard:
        command += ["--memcard", env["PS2_MEMCARD"]]
    return command


def live_catalogue_lines(control):
    if control.pending or control.active != control.allowed:
        raise ValueError("Initial live group state has not been acknowledged")
    yield "MIPS_LIVE_GROUPS_V1"
    yield str(control.allowed)
    for name, row in control.groups.items():
        reason = "".join(ch if ord(ch) >= 32 and ord(ch) != 127 else " " for ch in row["reason"])
        yield "\t".join((field(name), str(row["bit"]), row["kind"], field(reason)))
    yield "END"


def run_live_supervisor(command, env, session, names):
    root = session.absolute()
    control = c_live_group_control(root / "control", names)
    target = root / "native-groups.txt"
    temporary = root / "native-groups.tmp"
    with subprocess.Popen(command, cwd=WORKSPACE_DIR, env=env) as process:
        while process.poll() is None:
            try:
                if control.poll():
                    payload = "\n".join(live_catalogue_lines(control)) + "\n"
                    temporary.write_text(payload, encoding="utf-8", newline="\n")
                    temporary.rename(target)
                    break
            except (OSError, ValueError, KeyError, TypeError) as error:
                print("Native live controls disabled:", error, flush=True)
                try:
                    temporary.write_text("REFUSED\n", encoding="utf-8", newline="\n")
                    temporary.rename(target)
                except OSError:
                    pass
                break
            time.sleep(0.05)
        return process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("catalogue", "launch", "import-settings",
                                           "direct-defaults", "direct-preview", "direct-launch", "direct-options"))
    parser.add_argument("--disc-folder", type=Path, default=Path("PS2_GAME"))
    parser.add_argument("--patch-dir", type=Path, default=Path("runtime/patches"))
    parser.add_argument("--runner", type=Path)
    parser.add_argument("--bridge", type=Path)
    parser.add_argument("--memcard", type=Path)
    parser.add_argument("--parent-hwnd", type=int)
    parser.add_argument("--group", action="append", default=[])
    parser.add_argument("--patch-mode", choices=tuple(PATCH_MODES.values()), default="hybrid-jit")
    parser.add_argument("--prepare-missing", action="store_true")
    parser.add_argument("--live-session", type=Path)
    parser.add_argument("--runtime-option", action="append", default=[])
    parser.add_argument("--direct-tool", choices=COMMAND_TOOLS, default=COMMAND_TOOLS[0])
    parser.add_argument("--direct-arg", action="append", default=[])
    parser.add_argument("--direct-help", action="store_true")
    parser.add_argument("--aspect-file", type=Path)
    parser.add_argument("--deinterlace-file", type=Path)
    parser.add_argument("--toggle-fields", default="")
    parser.add_argument("--data-toggle-fields", default="")
    parser.add_argument("--catalogue-key")
    parser.add_argument("--aspect", choices=("4:3", "16:9", "21:9", "32:9", "native", "1:1"), default="4:3")
    parser.add_argument("--scale", choices=("1", "2", "3", "4"), default="1")
    parser.add_argument("--texture-upscale", choices=("0", "2"), default="0")
    parser.add_argument("--deinterlace", choices=tuple(map(str, range(10))), default="0")
    parser.add_argument("--speed", choices=("0", "50", "100", "150", "200"), default="100")
    parser.add_argument("--idle-skip", choices=("0", "1"), default="1")
    parser.add_argument("--discover-misses", type=int, choices=range(129), default=128)
    args = parser.parse_args()
    try:
        if args.action == "import-settings":
            saved = json.loads((WORKSPACE_DIR / "runtime/ps2-launcher-settings.json").read_text(encoding="utf-8"))
            print("\n".join(legacy_settings_lines(saved)), flush=True)
            return 0
        if args.action == "direct-options":
            print("\n".join(direct_transport(direct_option_records(args.direct_tool))), flush=True)
            return 0
        if args.action == "direct-defaults":
            print("\n".join(direct_transport(direct_defaults(args.disc_folder, args.direct_tool))), flush=True)
            return 0
        if args.action in ("direct-preview", "direct-launch"):
            if args.direct_tool == "Native runner" and args.runner is None:
                raise ValueError("Choose a native runner")
            list(direct_transport(args.direct_arg))
            direct = direct_command(args.direct_tool, args.runner, args.direct_arg, args.direct_help)
            if args.action == "direct-preview":
                print("\n".join(direct_transport([subprocess.list2cmdline(direct)])), flush=True)
                return 0
            disc, elf = None, None
        else:
            disc = args.disc_folder.resolve(strict=True)
            elf = resolve_boot_elf(disc)
        if args.action == "catalogue":
            catalogue = inspect_catalogue(elf, args.patch_dir.resolve())
            if catalogue is None:
                raise ValueError("No matching PNACH found")
            print("\n".join(catalogue_lines(catalogue)), flush=True)
            return 0
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(("PS2_", "EE_WEBGPU_")) and k != "LLVM_PROFILE_FILE"}
        env.update(EE_WEBGPU_ASPECT=args.aspect, PS2_SCALE=args.scale,
                   PS2_TEXTURE_UPSCALE=args.texture_upscale, EE_WEBGPU_DEINTERLACE=args.deinterlace,
                   PYTHONUNBUFFERED="1", PS2_LAUNCHER_LIVE_PROGRESS="1",
                   PS2_NATIVE_LAUNCHER_PROGRESS="1")
        for key, path in (("EE_WEBGPU_ASPECT_FILE", args.aspect_file),
                          ("EE_WEBGPU_DEINTERLACE_FILE", args.deinterlace_file)):
            if path is not None:
                path = path.resolve(strict=True)
                if not path.is_file():
                    raise ValueError("Presentation setting file is not a regular file")
                env[key] = str(path)
        if args.parent_hwnd is not None:
            if not 0 < args.parent_hwnd <= (1 << 64) - 1:
                raise ValueError("Invalid parent HWND")
            env["PS2_GS_PARENT_HWND"] = str(args.parent_hwnd)
            print(f"Native launcher: embedded parent HWND={args.parent_hwnd}", flush=True)
        else:
            print("Native launcher: separate game window", flush=True)
        unpatched_mode = (parse_runtime_options(args.runtime_option)["session_mode"]
                          if args.action == "launch" and not args.group else None)
        if args.memcard and unpatched_mode != "Recover translation cache" and not args.direct_help:
            card = args.memcard.resolve(strict=True)
            if not card.is_file() or card.stat().st_size != 8650752:
                raise ValueError("Choose an 8,650,752-byte raw memory card image")
            env["PS2_MEMCARD"] = str(card)
        if args.action == "direct-launch":
            if args.group or args.live_session or args.catalogue_key:
                raise ValueError("Direct sessions do not use launcher patch selection")
            if args.parent_hwnd is not None and (args.direct_help or "--gs-webgpu-window" not in direct):
                raise ValueError("Direct embedding requires --gs-webgpu-window")
            command = direct
        elif args.group:
            if not args.catalogue_key or not args.runner:
                raise ValueError("Patched launch requires a refreshed catalogue and runner")
            catalogue = inspect_catalogue(elf, args.patch_dir.resolve())
            if catalogue is None or catalogue.key != args.catalogue_key:
                raise ValueError("ELF or PNACH changed; refresh the patch catalogue")
            command = patched_command(args, catalogue, disc, env)
        else:
            if args.catalogue_key or args.prepare_missing or args.live_session:
                raise ValueError("Patched launch requires selected groups")
            command = unpatched_command(args, disc, elf, env)
        if args.live_session:
            result = run_live_supervisor(command, env, args.live_session, args.group)
        else:
            result = subprocess.call(command, cwd=WORKSPACE_DIR, env=env)
        print(f"Native launcher: supervisor exited {result} (0x{result & 0xffffffff:08X})", flush=True)
        return result
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.SubprocessError) as error:
        print("Native launcher backend refused:", error, flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
