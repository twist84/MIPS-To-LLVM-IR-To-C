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
from r5900_layout import WORKSPACE_DIR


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
               "--runner", str(args.runner.resolve(strict=True))]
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
    if getattr(args, "live_session", None):
        if (args.patch_mode not in ("hybrid-jit", "sparse-aot") or args.discover_misses or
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
    parser.add_argument("action", choices=("catalogue", "launch", "import-settings"))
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
                   PYTHONUNBUFFERED="1")
        if args.parent_hwnd is not None:
            if not 0 < args.parent_hwnd <= (1 << 64) - 1:
                raise ValueError("Invalid parent HWND")
            env["PS2_GS_PARENT_HWND"] = str(args.parent_hwnd)
            print(f"Native launcher: embedded parent HWND={args.parent_hwnd}", flush=True)
        else:
            print("Native launcher: separate game window", flush=True)
        if args.memcard:
            card = args.memcard.resolve(strict=True)
            if not card.is_file() or card.stat().st_size != 8650752:
                raise ValueError("Choose an 8,650,752-byte raw memory card image")
            env["PS2_MEMCARD"] = str(card)
        if args.group:
            if not args.catalogue_key or not args.runner:
                raise ValueError("Patched launch requires a refreshed catalogue and runner")
            catalogue = inspect_catalogue(elf, args.patch_dir.resolve())
            if catalogue is None or catalogue.key != args.catalogue_key:
                raise ValueError("ELF or PNACH changed; refresh the patch catalogue")
            command = patched_command(args, catalogue, disc, env)
        else:
            if args.catalogue_key or args.prepare_missing or args.live_session:
                raise ValueError("Patched launch requires selected groups")
            # Fixed batch arguments only; user paths travel through the
            # existing environment protocol, not a generated shell command.
            env.update(PS2_DISC_ROOT=str(disc), EE_WEBGPU_WINDOW="1", EE_WEBGPU_SNAPSHOT="1",
                       PS2_SPEED_PERCENT=args.speed, PRECOMPILE_ALL="1",
                       MAX_REPLAY_DISPATCHES="4294967295", BOOT_TIMEOUT_SECONDS="86400")
            command = ["cmd.exe", "/d", "/c", r"scripts_r5900\run_ps2_game.bat", "--full", "--neutral"]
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
