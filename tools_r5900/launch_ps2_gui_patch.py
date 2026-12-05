#!/usr/bin/env python3
"""Explicit GUI patch launch using authenticated prepared native artifacts."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import audit_ps2_patch_spans as audit
import launch_ps2_data_patch as data_launch
import launch_ps2_optimized_patch as optimized
import prepare_ps2_patch_runtime as runtime
from ps2_patch_catalogue import inspect_catalogue, preview_selection
from r5900_layout import GENERATED_DIR, RUNTIME_DIR
from resolve_ps2_boot import resolve_boot_elf

PRESENTATION_KEYS = ("EE_WEBGPU_ASPECT", "EE_WEBGPU_ASPECT_FILE",
                     "EE_WEBGPU_DEINTERLACE", "EE_WEBGPU_DEINTERLACE_FILE",
                     "PS2_GS_PARENT_HWND", "PS2_SCALE", "PS2_TEXTURE_UPSCALE")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def split_selection(catalogue, groups, *, allow_mixed=False):
    ordered = preview_selection(catalogue, groups)["groups"]
    require(bool(ordered), "no patch groups selected")
    kinds = {row["name"]: row["kind"] for row in catalogue.groups}
    accepted = ("executable", "ram", "mixed") if allow_mixed else ("executable", "ram")
    require(all(kinds[name] in accepted for name in ordered),
            "mixed groups require Hybrid JIT; review groups remain unsupported")
    return ([name for name in ordered if kinds[name] in ("executable", "mixed")],
            [name for name in ordered if kinds[name] == "ram"])


def candidate_records(root, catalogue, executable):
    """Filter cheaply; never trust these records without full authentication."""
    for pair in sorted(root.glob("runtime-pair-*")):
        if not pair.is_dir() or pair.is_symlink() or pair.resolve() != pair:
            continue
        try:
            record = json.loads((pair / "runtime-pair.json").read_bytes())
            inputs = record["inputs"]
            projection = inputs["projection"]
            if (projection["original_elf"] != catalogue.identity or
                    projection["patch_sha256"] != catalogue.patch.sha256 or
                    (executable and projection["groups"] != executable)):
                continue
            key = inputs["generation"]
            require(isinstance(key, str) and re.fullmatch(r"[0-9a-f]{64}", key),
                    "invalid matched generation identity")
            generation = root / ("matched-" + key[:24])
            require(generation.is_dir() and not generation.is_symlink() and
                    generation.resolve() == generation, "matched generation missing or redirected")
            yield pair, generation
        except (OSError, ValueError, KeyError, TypeError):
            continue


def authenticate_selection(elf, directory, catalogue, executable, ram, pair, generation, runner):
    record = runtime.validate_pair(pair, elf, directory, runtime=True)
    inputs = record["inputs"]
    projection = inputs["projection"]
    require(projection["original_elf"] == catalogue.identity and
            projection["patch_sha256"] == catalogue.patch.sha256 and
            (not executable or projection["groups"] == executable),
            "prepared pair selection differs")
    if ram:
        return data_launch.authenticate(elf, pair, directory, generation, directory,
                                        ram, runner, combined=bool(executable))
    _, reference = audit.original_inventory(generation, catalogue.identity)
    require(reference["generation"] == inputs["generation"] and
            reference["comparison_sha256"] == inputs["comparison_sha256"] and
            reference["metadata_sha256"] == inputs["arms"]["original"]["metadata_sha256"],
            "matched executable ownership differs")
    return None, {"schema": "ps2-executable-gui-launch-v1",
                  "original_elf": catalogue.identity,
                  "patch_sha256": catalogue.patch.sha256,
                  "pair": record["key"], "ownership": reference,
                  "pair_receipt_sha256": runtime.pub.digest(pair, "runtime-pair.json"),
                  "executable_groups": executable,
                  "executable_plan_sha256": record["files"][runtime.PLAN],
                  "library_sha256": record["files"]["original/" + runtime.pub.LIB],
                  "projected_library_sha256": record["files"]["projected/" + runtime.pub.LIB],
                  "runner_sha256": runtime.ir.digest(runner)}


class NoPreparedPair(ValueError):
    """No eligible prepared pair was found; never signals a failed authentication."""


def select_pair(root, elf, directory, catalogue, executable, ram, runner, expected=None):
    errors = []
    for pair, generation in candidate_records(root, catalogue, executable):
        try:
            plan, receipt = authenticate_selection(elf, directory, catalogue, executable,
                                                   ram, pair, generation, runner)
            if expected is not None:
                require(receipt == expected, "retained optimized configuration differs")
            return pair, generation, plan, receipt
        except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
            errors.append(pair.name + ": " + str(error))
    if errors:
        raise ValueError("Patched launch refused: " + "; ".join(errors))
    raise NoPreparedPair("No matching prepared pair. Prepare the exact selection or explicitly select Unpatched.")


def presentation_environment(env, parent):
    # Pass only the existing host presentation controls/current HWND.
    for key in PRESENTATION_KEYS:
        env.pop(key, None)
        if key in parent:
            env[key] = parent[key]
    return env


def baseline_environment(card, parent):
    env = {k: v for k, v in parent.items()
           if not k.startswith(("PS2_", "EE_WEBGPU_")) and k != "LLVM_PROFILE_FILE"}
    if card is not None:
        env["PS2_MEMCARD"] = str(card)
    env.update(PS2_EE_DIRECT_DISPATCH="1", PS2_EE_SUCCESSOR_LINKS="0",
               PS2_EE_REUSE_EVENT_BUDGET="0", PS2_IDLE_SKIP="0",
               PS2_PROFILE_HORIZON="0", PS2_HOST_AUDIO="0", PS2_SPEED_PERCENT="0")
    return presentation_environment(env, parent)


def command_for(runner, pair, data_plan, disc, executable, libraries=None):
    command = data_launch.command_for(runner, pair, data_plan, disc, True,
                                      4294967295, combined=bool(executable))
    if data_plan is None:
        command = [arg for arg in command if not arg.startswith("--patch-data-vsync-plan=")]
    if libraries is not None:
        require(bool(executable) and data_plan is not None, "optimized launch requires both plans")
        command[2] = str(libraries[0])
        index = next(i for i, arg in enumerate(command) if arg.startswith("--patch-vsync-library="))
        command[index] = "--patch-vsync-library=" + str(libraries[1])
    command.append("--ee-clock=reference-compat")
    return command


def hybrid_command(args, elf, disc, directory, runner, card, executable, ram):
    require(bool(executable), "Hybrid patch launch requires an executable selection; use Authenticated for RAM-only.")
    require(not args.prepare_missing, "Hybrid modes prepare sparse artifacts automatically.")
    require(0 <= args.discover_misses <= 128, "Ordinary discovery budget must be 0–128.")
    live_kind = getattr(args, "live_control_kind", None)
    live_dir = getattr(args, "live_control_dir", None)
    require(bool(live_kind) == bool(live_dir), "Live control requires a kind and session directory.")
    if live_kind:
        require(not args.discover_misses and not args.toggle_field and not args.data_toggle_field,
                "Live control cannot be combined with discovery or scheduled toggles.")
        require((live_kind == "executable" and not ram) or
                (live_kind == "ram" and bool(ram) and args.mode == "hybrid-jit") or
                live_kind == "groups",
                "Live control requires an isolated executable selection or a fixed JIT executable and RAM selection.")
    if args.mode == "sparse-aot":
        require(not ram and not args.discover_misses and not args.data_toggle_field and args.bridge is None,
                "Sparse AOT requires executable-only selection without ORC or ordinary discovery.")
    if args.toggle_field:
        require(not ram and not args.discover_misses and not args.data_toggle_field,
                "Executable toggles require isolated same-CFG execution without RAM or discovery.")
    if args.data_toggle_field:
        require(bool(ram) and not args.discover_misses and not args.toggle_field,
                "RAM toggles require RAM groups and fixed executable code without discovery.")
    command = [sys.executable, str(Path(__file__).with_name("prepare_ee_patch_jit.py")),
               str(elf), "--patch-dir", str(directory), "--catalogue-key", args.catalogue_key,
               "--runner", str(runner), "--execute", "--disc-folder", str(disc),
               "--window", "--cache-stage", "--allow-jump-tables"]
    if args.mode == "sparse-aot":
        command.append("--use-overlay")
    else:
        require(args.mode == "hybrid-jit" and args.bridge is not None,
                "Hybrid JIT requires a native ORC bridge.")
        bridge = args.bridge.resolve(strict=True)
        require(bridge.is_file(), "Choose an existing native ORC bridge.")
        command += ["--bridge", str(bridge), "--cache-native", "--partition-mixed"]
        if not args.toggle_field and live_kind != "executable":
            command.append("--allow-injected")
        if args.discover_misses:
            command += ["--discover-misses", str(args.discover_misses)]
    if live_kind:
        command += ["--live-control-kind", live_kind, "--live-control-dir", str(live_dir)]
    for name in executable:
        command.append("--group=" + name)
    for name in ram:
        command.append("--data-group=" + name)
    for field in args.toggle_field:
        command += ["--toggle-field", str(field)]
    for field in args.data_toggle_field:
        command += ["--data-toggle-field", str(field)]
    if args.idle_skip:
        command.append("--idle-skip")
    if card is not None:
        command += ["--memcard", str(card)]
    return command


def run(args):
    disc = args.disc_folder.resolve(strict=True)
    elf = resolve_boot_elf(disc).resolve(strict=True)
    directory = args.patch_dir.resolve(strict=True)
    catalogue = inspect_catalogue(elf, directory)
    require(catalogue is not None and catalogue.key == args.catalogue_key,
            "ELF/PNACH changed; refresh and select again")
    executable, ram = split_selection(catalogue, args.group, allow_mixed=args.mode == "hybrid-jit")
    boot = any(write.timing == 0 for group in catalogue.patch.groups
               if group.name in executable for write in group.writes)
    require(not boot or args.mode in ("hybrid-jit", "sparse-aot"),
            "Boot patches require Hybrid JIT or Sparse AOT and a fresh launch.")
    root = (GENERATED_DIR / "patches" / catalogue.game).resolve()
    require(root == (GENERATED_DIR / "patches" / catalogue.game).absolute(),
            "redirected patch artifact directory")
    parent = dict(os.environ)
    card = args.memcard.resolve(strict=True) if args.memcard else None
    if card is not None:
        require(card.is_file() and card.stat().st_size == 8650752, "raw PS2 memory card required")
    if args.mode in ("hybrid-jit", "sparse-aot"):
        runner = args.runner.resolve(strict=True)
        require(runner.is_file(), "choose an existing native runner in Direct command")
        command = hybrid_command(args, elf, disc, directory, runner, card, executable, ram)
        print("Preparing sparse patch selection (existing original AOT required).", flush=True)
        return subprocess.run(command, env=baseline_environment(card, parent), check=False).returncode
    accepted = libraries = evidence = native_dir = guest_dir = source = None
    if args.mode == "optimized":
        require(executable and ram and card is not None,
                "optimized mode requires both accepted patch selections and the accepted memory card")
        experiments = (RUNTIME_DIR / catalogue.game / "experiments").resolve(strict=True)
        evidence = experiments / "patch-pipeline-p6e4h.zip"
        native_dir = experiments / "patch-native-vu1-p6e4f"
        guest_dir = experiments / "patch-guest-pgo-p6e4g"
        accepted = optimized.accepted_receipt(evidence)
        source = optimized.host.git_identity(Path(__file__).resolve().parents[1])
        require(source["r5900"] in optimized.ACCEPTED_CHECKOUT_PINS, "optimized runner source pin differs")
        optimized.verify_file(card, accepted["inputs"]["memcard"])
        runner, libraries = optimized.retained_paths(native_dir, guest_dir, accepted)
        expected = accepted["authentication"]
        require(executable == expected["executable_groups"] and set(ram) == set(expected["groups"]),
                "selected groups differ from accepted optimized configuration")
        ram = expected["groups"]
        env = presentation_environment(optimized.interactive_environment(card, accepted), parent)
    else:
        runner = args.runner.resolve(strict=True)
        require(runner.is_file(), "choose an existing native runner in Direct command")
        expected = None
        env = baseline_environment(card, parent)
    try:
        pair, generation, plan, receipt = select_pair(root, elf, directory, catalogue,
                                                      executable, ram, runner, expected)
    except NoPreparedPair:
        if args.mode != "authenticated" or not args.prepare_missing:
            raise
        require(bool(executable), "RAM-only launch requires an existing authenticated original arm")
        from prepare_ps2_gui_patch import prepare_selection
        print("Preparing missing executable selection; existing caches remain read-only.", flush=True)
        pair, generation = prepare_selection(root, elf, directory, catalogue, executable, runner)
        plan, receipt = authenticate_selection(elf, directory, catalogue, executable,
                                               ram, pair, generation, runner)
    runner_hash = runtime.ir.digest(runner)
    print(json.dumps({"schema": "ps2-authenticated-gui-launch-v1", "mode": args.mode,
                      "catalogue_key": catalogue.key, "authentication": receipt,
                      "selected_executable_groups": executable, "selected_ram_groups": ram,
                      "optimized_library_sha256": accepted["library_sha256"]["pgo"] if accepted else None,
                      "memory_card_discard_writes": True, "interactive": True,
                      "runtime_launch_allowed": False}, indent=2), flush=True)
    with tempfile.TemporaryDirectory(prefix="ps2-gui-patch-") as temp:
        plan_path = None
        if plan is not None:
            plan_path = Path(temp) / "data-vsync.txt"
            plan_path.write_bytes(plan)
        current = inspect_catalogue(elf, directory)
        require(current is not None and current.key == catalogue.key,
                "patch catalogue changed")
        current_code, current_ram = split_selection(current, args.group)
        require(current_code == executable and set(current_ram) == set(ram) and
                authenticate_selection(elf, directory, current, executable, ram,
                                       pair, generation, runner) == (plan, receipt) and
                runtime.ir.digest(runner) == runner_hash and
                (plan_path is None or plan_path.read_bytes() == plan),
                "patch launch inputs changed")
        if accepted is not None:
            require(optimized.accepted_receipt(evidence) == accepted and
                    optimized.host.git_identity(Path(__file__).resolve().parents[1]) == source and
                    optimized.retained_paths(native_dir, guest_dir, accepted) == (runner, libraries),
                    "optimized launch inputs changed")
            optimized.verify_file(card, accepted["inputs"]["memcard"])
        command = command_for(runner, pair, plan_path, disc, executable, libraries)
        result = subprocess.run(command, env=env, check=False).returncode
        if accepted is not None:
            optimized.verify_file(card, accepted["inputs"]["memcard"])
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("disc-folder", "patch-dir", "runner"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--memcard", type=Path)
    parser.add_argument("--catalogue-key", required=True)
    parser.add_argument("--mode", choices=("authenticated", "optimized", "hybrid-jit", "sparse-aot"), required=True)
    parser.add_argument("--bridge", type=Path)
    parser.add_argument("--discover-misses", type=int, default=0)
    parser.add_argument("--toggle-field", type=int, action="append", default=[])
    parser.add_argument("--data-toggle-field", type=int, action="append", default=[])
    parser.add_argument("--idle-skip", action="store_true")
    parser.add_argument("--live-control-kind", choices=("executable", "ram", "groups"))
    parser.add_argument("--live-control-dir", type=Path)
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--prepare-missing", action="store_true")

    args = parser.parse_args()
    try:
        require(not args.prepare_missing or args.mode == "authenticated",
                "only Authenticated mode uses full-pair preparation")
        require(args.mode in ("hybrid-jit", "sparse-aot") or not
                (args.bridge or args.discover_misses or args.toggle_field or
                 args.data_toggle_field or args.idle_skip or args.live_control_kind or args.live_control_dir),
                "hybrid options require a hybrid launch mode")
        return run(args)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        print("GUI patch launch refused:", error, flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
