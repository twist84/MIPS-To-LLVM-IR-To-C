#!/usr/bin/env python3
"""Authenticated retail VU1 capture corpus and isolated arithmetic benchmark."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import struct
import subprocess
import zipfile

from vu1_shortcut import transform as native_mul
from vu1_native_add import transform as native_add
from vu1_flag_liveness import transform as flag_liveness
from vu1_flag_read_mask import transform as flag_read_mask
from vu1_flag_local import transform as flag_local
from vu1_private_noalias import transform as private_noalias

TARGETS = {
    (0x0730, "80e18246ed4922d9"): 52,
    (0x0620, "a915d89f3ba0632f"): 49,
    (0x0130, "d24243d85623a7b6"): 28,
    (0x0420, "98852bb5a156b5ea"): 44,
    (0x05a0, "bf5c11d796155398"): 46,
}
ABI = 20
MAGIC = 0x31525556
MEMORY = 16384
STATE = 600
MAX_PATH = 16 * 1024 * 1024
MAX_RECORD = 2 * MAX_PATH + 3 * MEMORY + 2 * STATE + 400000 + 256
POLICIES = ("interpreter", "accurate", "native-mul", "native-mul-add")
P14_CAPTURE_SHA = "a56085950c08abf7295914808191f37f7a7b7d783bc8a865c0ffe1fce170ca9f"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def record_metadata(data):
    """Parse the explicit little-endian VUR1 format; reject incomplete records."""
    require(len(data) <= MAX_RECORD, "oversized replay record")
    pos = 0

    def take(count):
        nonlocal pos
        require(0 <= count <= len(data) - pos, "truncated replay record")
        value = data[pos:pos + count]
        pos += count
        return value

    def u32():
        return struct.unpack("<I", take(4))[0]

    def sized(limit):
        count = u32()
        require(count <= limit, "oversized replay payload")
        return take(count)

    magic, version, abi, pc, top, itop, code_hash, ordinal = struct.unpack("<6I2Q", take(40))
    identity = (pc, f"{code_hash:016x}")
    require(magic == MAGIC and version == 1 and abi == ABI and identity in TARGETS and ordinal > 0,
            "unsupported VU1 replay identity or format")
    code = take(MEMORY)
    before_state = take(STATE)
    before_data = take(MEMORY)
    before_path = sized(MAX_PATH)
    after_state = take(STATE)
    after_data = take(MEMORY)
    after_path = sized(MAX_PATH)
    kick_count = u32()
    require(kick_count <= 100000, "oversized kick trace")
    take(kick_count * 4)
    last_pc, lower, upper, pairs, cycles, reject, address, tag_address, qwc, staged, tag = struct.unpack(
        "<10IQ", take(48))
    accepted = u32()
    require(pos == len(data) and accepted in (0, 1) and reject <= 3,
            "invalid replay result or trailing bytes")
    if accepted:
        require(0 < pairs <= 100000 and cycles >= pairs and reject == 0 and
                last_pc < MEMORY and last_pc % 8 == 0 and after_path.startswith(before_path),
                "invalid accepted replay outcome")
    return {
        "pc": pc, "code_fnv1a64": identity[1], "index": TARGETS[identity],
        "ordinal": ordinal, "abi": abi, "accepted": bool(accepted), "top": top, "itop": itop,
        "pairs": pairs, "cycles": cycles, "last_pc": last_pc, "kicks": kick_count,
        "input_sha256": sha(struct.pack("<II", top, itop) + code + before_state + before_data + before_path),
        "output_sha256": sha(after_state + after_data + after_path),
        "before_path_bytes": len(before_path), "after_path_bytes": len(after_path),
    }


def capture_manifest(out, native, inventory, source, flags):
    """Archive only the five authenticated IR/object pairs and sampled launch states."""
    report = json.loads((out / "capture-run/report.json").read_text(encoding="utf-8"))
    stats = report["vu1_aot"]["replay_capture"]
    require(stats["errors"] == 0, "VU1 state capture failed")
    targets = {(row["pc"], row["code_fnv1a64"]): row for row in stats["targets"]}
    require(set(targets) == set(TARGETS), "capture target inventory differs")
    records = []
    unique = {key: set() for key in TARGETS}
    counts = {key: 0 for key in TARGETS}
    for path in sorted((out / "vu1-states").glob("*.vur")):
        require(path.stat().st_size <= MAX_RECORD, "oversized replay record")
        data = path.read_bytes()
        row = record_metadata(data)
        identity = (row["pc"], row["code_fnv1a64"])
        expected_name = f"{row['pc']:04x}-{row['code_fnv1a64']}-{row['ordinal']:012d}.vur"
        require(path.name == expected_name and row["accepted"], "unexpected or rejected retail capture")
        counts[identity] += 1
        unique[identity].add(row["input_sha256"])
        records.append(dict(row, path=path.relative_to(out).as_posix(), sha256=sha(data)))
    for identity, row in targets.items():
        require(counts[identity] == row["written"] and row["seen"] >= row["written"] and
                len(unique[identity]) >= 2, f"insufficient diverse launch states: {identity}")
    retained = {}
    destination = out / "replay-inputs"
    destination.mkdir()
    for index in TARGETS.values():
        for name in (f"ir/program_{index}.ll", f"program_{index}.obj"):
            path = native / name
            require(digest(path) == inventory[name], "capture native artifact identity differs")
            target = destination / Path(name).name
            shutil.copyfile(path, target)
            retained[target.relative_to(out).as_posix()] = inventory[name]
    return {"schema": "vu1-retail-replay-v1", "source": source, "capture_flags": flags,
            "native_inventory": retained, "targets": list(targets.values()), "records": records,
            "performance_measurement": False}


def dynamic_ir(source, index, policy, windows):
    """Reuse original lifted IR, preserving exact metadata and microcode guards."""
    require(policy in POLICIES[1:], "invalid native policy")
    if policy != "accurate" and source.count("@vu_mul4(") > 1:
        source = native_mul(source)
    if policy == "native-mul-add" and source.count("@vu_add4(") > 1:
        source = native_add(source)
    for symbol in ("ee_vu1_aot_info", "ee_vu1_aot_code", "ee_vu1_program"):
        old = f"@{symbol}_{index}("
        require(source.count(old) == 1, f"missing or ambiguous static export: {old}")
        source = source.replace(old, f"@{symbol}(")
        pattern = rf"(?m)^define dso_local hidden (ptr|i32) @{symbol}\("
        replacement = r"define dso_local dllexport \1 @" if windows else r"define dso_local \1 @"
        source, count = re.subn(pattern, replacement + symbol + "(", source)
        require(count == 1, f"unexpected export linkage: {symbol}")
    return source


def load_corpus(archive_path, expected_sha, out):
    require(digest(archive_path) == expected_sha, "capture archive SHA-256 differs")
    with zipfile.ZipFile(archive_path) as archive:
        names = archive.namelist()
        require(len(names) == len(set(names)) and archive.testzip() is None, "capture archive CRC or duplicate entry")
        receipt = json.loads(archive.read("relaxed-runtime.json"))
        require(receipt["error"] is None and not receipt["performance_accepted"], "invalid capture receipt")
        manifest = receipt["vu1_state_capture"]
        require(manifest["schema"] == "vu1-retail-replay-v1" and manifest["source"] == receipt["source"] and
                manifest["performance_measurement"] is False, "invalid replay corpus provenance")
        expected_inventory = {f"replay-inputs/program_{index}.{ext}" for index in TARGETS.values() for ext in ("ll", "obj")}
        require(set(manifest["native_inventory"]) == expected_inventory, "unexpected native corpus inventory")
        for name, checksum in manifest["native_inventory"].items():
            index = int(Path(name).stem.split("_")[1])
            original = f"ir/program_{index}.ll" if name.endswith(".ll") else f"program_{index}.obj"
            require(receipt["native_inventory"][original] == checksum, "native corpus provenance differs")
            data = archive.read(name)
            require(sha(data) == checksum, "native corpus hash differs")
            dest = out / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
        seen = {key: set() for key in TARGETS}
        paths = set()
        for row in manifest["records"]:
            name = f"vu1-states/{row['pc']:04x}-{row['code_fnv1a64']}-{row['ordinal']:012d}.vur"
            require(row["path"] == name and name not in paths and archive.getinfo(name).file_size <= MAX_RECORD,
                    "invalid replay record path, duplicate or size")
            paths.add(name)
            data = archive.read(name)
            require(sha(data) == row["sha256"], "capture state hash differs")
            parsed = record_metadata(data)
            require(parsed == {k: v for k, v in row.items() if k not in ("path", "sha256")} and parsed["accepted"],
                    "capture state metadata differs")
            seen[(row["pc"], row["code_fnv1a64"])].add(row["input_sha256"])
            dest = out / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
        require(all(len(values) >= 2 for values in seen.values()), "capture corpus lacks diversity")
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--capture-archive", type=Path, required=True)
    parser.add_argument("--expected-sha256", default=P14_CAPTURE_SHA,
                        help="expected capture archive digest; defaults to authenticated P14 corpus")
    parser.add_argument("--fixture", type=Path, required=True)
    parser.add_argument("--clang", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--repetitions", type=int, default=256)
    parser.add_argument("--jobs", type=int, default=4, help="parallel library compilation; timed invocations remain serial")
    parser.add_argument("--march", default="native")
    parser.add_argument("--flag-liveness", action="store_true", help="compare accurate native with exact dead-history elimination")
    parser.add_argument("--flag-read-mask", action="store_true", help="compare accurate, liveness and liveness plus mask-based history reads")
    parser.add_argument("--flag-combined", action="store_true", help="compare selected flags, flag localization, and arithmetic composition")
    parser.add_argument("--final-vu1", action="store_true", help="compare localized and private noalias state with and without selected arithmetic")
    parser.add_argument("--rounds", type=int, default=1, help="repeat matched measurements with rotated order")
    args = parser.parse_args()
    require(1 <= args.jobs <= 32 and 1 <= args.repetitions <= 100000 and 1 <= args.rounds <= 16, "invalid replay limits")
    require(sum((args.flag_liveness, args.flag_read_mask, args.flag_combined, args.final_vu1)) <= 1, "select one experiment")
    policies = (("accurate", "flags-local", "flags-local-noalias", "flags-arithmetic",
                 "flags-local-arithmetic", "flags-local-noalias-arithmetic") if args.final_vu1 else
                ("accurate", "flags-selected", "flags-local", "arithmetic-selected", "flags-arithmetic")
                if args.flag_combined else ("accurate", "flag-liveness", "flag-liveness-mask") if args.flag_read_mask else
                ("accurate", "flag-liveness") if args.flag_liveness else POLICIES)
    exact_policies = ("accurate", "flag-liveness", "flag-liveness-mask", "flags-selected", "flags-local", "flags-local-noalias")
    args.out = args.out.resolve()
    args.fixture = args.fixture.resolve(strict=True)
    args.clang = args.clang.resolve(strict=True)
    archive_path = Path(str(args.out) + ".zip")
    require(not archive_path.exists(), "use a fresh replay archive path")
    args.out.mkdir(parents=True, exist_ok=False)
    report = {"archive_sha256": args.expected_sha256, "fixture_sha256": digest(args.fixture),
              "clang_sha256": digest(args.clang), "march": args.march, "rows": [], "error": None,
              "policies": policies, "rounds": args.rounds, "flag_liveness": args.flag_liveness,
              "flag_read_mask": args.flag_read_mask, "flag_combined": args.flag_combined,
              "final_vu1": args.final_vu1}
    try:
        manifest = load_corpus(args.capture_archive, args.expected_sha256, args.out)
        report["capture_source"] = manifest["source"]
        report["compiler"] = subprocess.check_output([str(args.clang), "--version"], text=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("PS2_", "EE_WEBGPU_")) and k != "LLVM_PROFILE_FILE"}
        windows = os.name == "nt"

        def compile_library(item):
            index, policy = item
            source = (args.out / f"replay-inputs/program_{index}.ll").read_text(encoding="utf-8")
            ir = args.out / f"{index}-{policy}.ll"
            flags_evidence = None
            mask_evidence = None
            local_evidence = None
            alias_evidence = None
            selected = policy in ("flags-selected", "flags-local", "flags-arithmetic", "flags-local-noalias",
                                  "flags-local-arithmetic", "flags-local-noalias-arithmetic")
            if policy in ("flag-liveness", "flag-liveness-mask") or (selected and index in (52, 49, 46)):
                source, flags_evidence = flag_liveness(source)
            if policy == "flag-liveness-mask" or (selected and index == 52):
                source, mask_evidence = flag_read_mask(source)
            if policy in ("flags-local", "flags-local-noalias", "flags-local-arithmetic", "flags-local-noalias-arithmetic"):
                # P18 program 44 showed no benefit from flag localization.
                if not args.final_vu1 or index != 44:
                    source, local_evidence = flag_local(source)
            if policy in ("flags-local-noalias", "flags-local-noalias-arithmetic"):
                source, alias_evidence = private_noalias(source)
            if policy in ("arithmetic-selected", "flags-arithmetic", "flags-local-arithmetic", "flags-local-noalias-arithmetic"):
                arithmetic_policy = "native-mul" if index in (28, 44) else "native-mul-add"
            elif policy in exact_policies:
                arithmetic_policy = "accurate"
            else:
                arithmetic_policy = policy
            ir.write_text(dynamic_ir(source, index, arithmetic_policy, windows), encoding="utf-8")
            library = ir.with_suffix(".dll" if windows else ".so")
            flags = ["-shared", "-fuse-ld=lld", "-O3", "-Wno-override-module", "-march=" + args.march]
            if windows:
                flags.append("-Wl,/noentry")
            else:
                flags.append("-fPIC")
            command = [str(args.clang), *flags, str(ir), "-o", str(library)]
            with ir.with_suffix(".log").open("wb") as log:
                subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
            return item, library, {"ir_sha256": digest(ir), "library_sha256": digest(library), "command": command,
                                   "flag_liveness": flags_evidence, "flag_read_mask": mask_evidence,
                                   "flag_local": local_evidence, "private_noalias": alias_evidence,
                                   "arithmetic_policy": arithmetic_policy}

        work = [(index, policy) for index in TARGETS.values() for policy in policies if policy != "interpreter"]
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            libraries = dict((item, (library, identity)) for item, library, identity in pool.map(compile_library, work))
        report["libraries"] = {f"{index}/{policy}": identity for (index, policy), (_, identity) in libraries.items()}
        # Keep timed measurements serial; rotate native policy order across inputs.
        for ordinal, row in enumerate(manifest["records"] * args.rounds):
            round_index = ordinal // len(manifest["records"])
            offset = ordinal % len(policies)
            order = policies[offset:] + policies[:offset]
            for policy in order:
                lib = "interpreter" if policy == "interpreter" else str(libraries[(row["index"], policy)][0])
                command = [str(args.fixture), "replay-state", str(args.out / row["path"]), lib, str(args.repetitions)]
                run = subprocess.run(command, env=env, capture_output=True, text=True, check=False)
                label = Path(row["path"]).stem + "-" + policy
                if args.rounds > 1:
                    label += f"-r{round_index + 1}"
                (args.out / (label + ".stdout.log")).write_text(run.stdout, encoding="utf-8")
                (args.out / (label + ".stderr.log")).write_text(run.stderr, encoding="utf-8")
                if run.returncode != 0:
                    if policy in exact_policies:
                        raise ValueError(f"accurate native replay rejected: {label}")
                    report.setdefault("rejected", []).append({"policy": policy, "capture": row["path"],
                                                              "returncode": run.returncode, "label": label})
                    continue
                result = json.loads(run.stdout.strip().splitlines()[-1])
                require(result["pc"] == row["pc"] and result["code_fnv1a64"] == row["code_fnv1a64"] and
                        result["ordinal"] == row["ordinal"] and result["repetitions"] == args.repetitions and
                        result["pairs"] > 0 and result["elapsed_ns"] > 0 and result["fallbacks"] == 0 and
                        result["native_runs"] == (0 if policy == "interpreter" else args.repetitions + 1),
                        f"isolated replay provenance differs: {label}")
                report["rows"].append(dict(result, policy=policy, capture=row["path"], round=round_index + 1,
                                           ns_per_pair=result["elapsed_ns"] / result["pairs"]))
                if policy in exact_policies:
                    require(all(result[key] for key in ("state_match", "data_match", "path_match", "issue_match", "kick_match")) and
                            result["pairs"] == row["pairs"] * args.repetitions, f"accurate capture replay differs: {label}")
        report["summary"] = {
            f"{index}/{policy}": {
                "captures": len({row["capture"] for row in rows}), "measurements": len(rows), "pairs": sum(row["pairs"] for row in rows),
                "elapsed_ns": sum(row["elapsed_ns"] for row in rows),
                "median_ns_per_pair": statistics.median(row["ns_per_pair"] for row in rows),
                "state_mismatches": sum(not row["state_match"] for row in rows),
                "data_mismatches": sum(not row["data_match"] for row in rows),
                "path_mismatches": sum(not row["path_match"] for row in rows),
                "issue_mismatches": sum(not row["issue_match"] for row in rows),
            }
            for index in TARGETS.values() for policy in policies
            if (rows := [row for row in report["rows"] if row["policy"] == policy and
                         TARGETS[(row["pc"], row["code_fnv1a64"])] == index])
        }
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError, zipfile.BadZipFile) as error:
        report["error"] = str(error)
        print("VU1 isolated replay stopped:", error)
    finally:
        (args.out / "replay-results.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        # The input corpus is already independently authenticated and retained.
        # Include generated policy IR, libraries, execution logs and receipt only.
        with zipfile.ZipFile(archive_path, "x", zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
            for path in sorted(args.out.iterdir()):
                if path.is_file():
                    archive.write(path, path.name)
        print("Isolated replay archive:", archive_path, flush=True)
    return 1 if report["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
