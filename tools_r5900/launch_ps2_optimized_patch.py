#!/usr/bin/env python3
"""Explicit interactive pilot using the accepted P6e.4h optimized patch pair.

Inspection is the default. No normal launcher substitution, training, cache
publication, source changes, or persistent memory card writes.
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

import launch_ps2_data_patch as launch
import replay_ps2_patch_host_pgo as host
import replay_ps2_patch_optimization as replay

ACCEPTED_SHA = "9a65b0c7e48c93470bfcc9688208a8db482e0c2069800513589378083b8c966c"
ACCEPTED_PIN = "873ccfaeb3a96440d48313cf1280835475084760"
# R5900 #9 squash merge; both commits have identical source tree 5a8e4370172d7c5e957c6c0612296d58c48f4737.
# Keep the historical receipt pin exact; admit only these two checkout identities.
ACCEPTED_CHECKOUT_PINS = frozenset((ACCEPTED_PIN, "dd3c350fbfc01dcd765d938a61973be9295d8b33"))
ARMS = ("original", "projected")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def accepted_receipt(path):
    # This is a deliberately exact allowlist, not trust in arbitrary
    # success flags from a user-selected archive. The accepted archive's
    # full bytes and raw replay evidence were independently audited.
    require(replay.digest(path) == ACCEPTED_SHA, "unrecognized optimized pipeline evidence")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "optimized pipeline archive CRC failure")
        receipt = json.loads(archive.read("pipeline-replay.json"))
        require(receipt["schema"] == "ps2-patched-pipeline-replay-v1" and receipt["error"] is None and
                receipt["source"]["r5900"] == ACCEPTED_PIN and
                receipt["observed_equivalence"] is True and
                receipt["candidate_above_repeat_variation"] is True and
                receipt["policy"] == dict(zip(replay.FLAGS, host.POLICY)),
                "optimized pipeline selection gate differs")
        require(host.sha_bytes(archive.read("data-vsync.txt")) ==
                receipt["authentication"]["plan_sha256"], "accepted data plan differs")
    return receipt


def verify_file(path, digest):
    require(path.is_file() and path.resolve(strict=True) == path and replay.digest(path) == digest,
            "retained artifact differs: " + str(path))
    return path


def retained_paths(native_dir, guest_dir, accepted):
    runner = verify_file(native_dir / "runner-native" / "ee_game_runner.exe",
                         accepted["authentication"]["runner_sha256"])
    require(host.dependencies(runner) == accepted["runner_dependencies"], "runner dependencies differ")
    for name, digest in accepted["runner_dependencies"].items():
        require(Path(name).name == name, "invalid dependency name")
        verify_file(runner.parent / name, digest)
    libraries = tuple(verify_file(guest_dir / ("guest-pgo-" + arm) / "use" / "game-translated.dll",
                                  accepted["library_sha256"]["pgo"][arm]) for arm in ARMS)
    return runner, libraries


def interactive_environment(card, accepted):
    rtc = int(accepted["environment"]["PS2_RTC_FIXED_UTC"])
    env = replay.replay_environment(card, accepted["environment"]["PS2_PAD0_SCRIPT"], rtc)
    require(host.comparable_environment(env) == accepted["environment"], "runtime policy differs")
    # Live controller input replaces recorded poll-index input. Leave
    # the tested async, native VU1 and idle policy fixed; no loose inherited
    # PS2 flags. Do not claim interactive execution is a deterministic replay.
    env.pop("PS2_PAD0_SCRIPT")
    return replay.policy_env(env, host.POLICY)


def interactive_command(runner, pair, plan, disc, libraries, max_dispatches):
    command = launch.command_for(runner, pair, plan, disc, True, max_dispatches, combined=True)
    command[2] = str(libraries[0])
    index = next(i for i, item in enumerate(command) if item.startswith("--patch-vsync-library="))
    command[index] = "--patch-vsync-library=" + str(libraries[1])
    command.append("--ee-clock=reference-compat")
    return command


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    for name in ("pair", "pair-patch-dir", "generation", "data-patch-dir", "disc-folder",
                 "memcard", "evidence", "native-dir", "guest-dir"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--max-dispatches", type=int, default=4294967295)
    parser.add_argument("--run", action="store_true", help="Explicitly start the guarded window pilot")
    args = parser.parse_args()
    try:
        for key in ("elf", "pair", "pair_patch_dir", "generation", "data_patch_dir",
                    "disc_folder", "memcard", "evidence", "native_dir", "guest_dir"):
            setattr(args, key, getattr(args, key).resolve(strict=True))
        require(1 <= args.max_dispatches <= 4294967295 and args.disc_folder.is_dir(),
                "invalid dispatch limit or disc directory")
        accepted = accepted_receipt(args.evidence)
        root = Path(__file__).resolve().parents[1]
        source = host.git_identity(root)
        require(source["r5900"] in ACCEPTED_CHECKOUT_PINS, "optimized runner source pin differs")
        card_digest = accepted["inputs"]["memcard"]
        require(args.memcard.stat().st_size == 8650752, "raw 8 MiB PS2 memory card required")
        verify_file(args.memcard, card_digest)
        runner, libraries = retained_paths(args.native_dir, args.guest_dir, accepted)
        auth_args = (args.elf, args.pair, args.pair_patch_dir, args.generation,
                     args.data_patch_dir, args.group, runner, True)
        plan, auth = launch.authenticate(*auth_args)
        require(auth == accepted["authentication"] and host.sha_bytes(plan) == auth["plan_sha256"],
                "selected executable/data groups or patch pair differs from optimized evidence")
        env = interactive_environment(args.memcard, accepted)
        receipt = {"schema": "ps2-optimized-interactive-pilot-v1", "evidence_sha256": ACCEPTED_SHA,
                   "authentication": auth, "library_sha256": accepted["library_sha256"]["pgo"],
                   "runner_dependencies": accepted["runner_dependencies"], "source": source,
                   "policy": accepted["policy"], "explicit_pilot": args.run,
                   "runtime_launch_allowed": False, "interactive": True,
                   "memory_card_discard_writes": True, "speed_percent": 0,
                   "audio": False, "disc_contents_hashed": False}
        print(json.dumps(receipt, indent=2), flush=True)
        if not args.run:
            return 0
        with tempfile.TemporaryDirectory(prefix="ps2-optimized-vsync-") as temp:
            plan_path = Path(temp) / "data-vsync.txt"
            plan_path.write_bytes(plan)
            require(accepted_receipt(args.evidence) == accepted and host.git_identity(root) == source and
                    retained_paths(args.native_dir, args.guest_dir, accepted) == (runner, libraries) and
                    launch.authenticate(*auth_args) == (plan, auth) and plan_path.read_bytes() == plan,
                    "optimized launch inputs changed")
            verify_file(args.memcard, card_digest)
            command = interactive_command(runner, args.pair, plan_path, args.disc_folder,
                                          libraries, args.max_dispatches)
            result = subprocess.run(command, env=env, check=False).returncode
            verify_file(args.memcard, card_digest)
            return result
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.SubprocessError) as error:
        print("Optimized patch pilot refused:", error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
