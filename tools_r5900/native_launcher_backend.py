#!/usr/bin/env python3
"""Thin, headless transport for the native raylib launcher.

Authentication, projection and native patch execution remain in the existing
supervisors. This is not an independent PNACH parser or trust boundary.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys

from ps2_patch_catalogue import inspect_catalogue, preview_selection
from resolve_ps2_boot import resolve_boot_elf
from r5900_layout import WORKSPACE_DIR


def field(value):
    return str(value).encode("utf-8").hex()


def catalogue_lines(catalogue):
    yield "MIPS_PATCH_CATALOGUE_V1"
    yield catalogue.key
    for row in catalogue.groups:
        meta = row["metadata"]
        name = row["name"]
        if any(ord(ch) < 32 or ord(ch) == 127 for ch in name):
            raise ValueError("unsupported control character in patch group name")
        description = "".join(ch if ord(ch) >= 32 and ord(ch) != 127 else " "
                              for ch in meta.get("description", ""))
        yield "\t".join((field(name), row["kind"], str(row["write_count"]),
                         meta.get("gsaspectratio", ""), field(description)))
    yield "END"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("catalogue", "launch"))
    parser.add_argument("--disc-folder", required=True, type=Path)
    parser.add_argument("--patch-dir", required=True, type=Path)
    parser.add_argument("--runner", type=Path)
    parser.add_argument("--bridge", type=Path)
    parser.add_argument("--memcard", type=Path)
    parser.add_argument("--group")
    parser.add_argument("--catalogue-key")
    parser.add_argument("--aspect", choices=("4:3", "16:9", "21:9", "32:9", "native", "1:1"), default="4:3")
    parser.add_argument("--scale", choices=("1", "2", "3", "4"), default="1")
    parser.add_argument("--texture-upscale", choices=("0", "2"), default="0")
    parser.add_argument("--deinterlace", choices=("0", "1"), default="0")
    parser.add_argument("--discover-misses", type=int, choices=range(129), default=128)
    args = parser.parse_args()
    try:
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
        if args.memcard:
            card = args.memcard.resolve(strict=True)
            if not card.is_file() or card.stat().st_size != 8650752:
                raise ValueError("Choose an 8,650,752-byte raw memory card image")
            env["PS2_MEMCARD"] = str(card)
        if args.group:
            if not args.catalogue_key or not args.runner or not args.bridge:
                raise ValueError("Hybrid JIT requires a refreshed catalogue, runner and bridge")
            catalogue = inspect_catalogue(elf, args.patch_dir.resolve())
            if catalogue is None or catalogue.key != args.catalogue_key:
                raise ValueError("ELF or PNACH changed; refresh the patch catalogue")
            selected = preview_selection(catalogue, [args.group])
            if selected["aspect"]:
                env["EE_WEBGPU_ASPECT"] = selected["aspect"]
            command = [sys.executable, str(WORKSPACE_DIR / "tools_r5900/launch_ps2_gui_patch.py"),
                       "--disc-folder", str(disc), "--patch-dir", str(args.patch_dir.resolve()),
                       "--catalogue-key", args.catalogue_key, "--mode", "hybrid-jit",
                       "--runner", str(args.runner.resolve(strict=True)),
                       "--bridge", str(args.bridge.resolve(strict=True)),
                       "--discover-misses", str(args.discover_misses), "--idle-skip",
                       "--group=" + args.group]
            if args.memcard:
                command += ["--memcard", env["PS2_MEMCARD"]]
        else:
            # Fixed batch arguments only; user paths travel through the
            # existing environment protocol, not a generated shell command.
            env.update(PS2_DISC_ROOT=str(disc), EE_WEBGPU_WINDOW="1", EE_WEBGPU_SNAPSHOT="1",
                       PS2_SPEED_PERCENT="100", PRECOMPILE_ALL="1",
                       MAX_REPLAY_DISPATCHES="4294967295", BOOT_TIMEOUT_SECONDS="86400")
            command = ["cmd.exe", "/d", "/c", r"scripts_r5900\run_ps2_game.bat", "--full", "--neutral"]
        return subprocess.call(command, cwd=WORKSPACE_DIR, env=env)
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.SubprocessError) as error:
        print("Native launcher backend refused:", error, flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
