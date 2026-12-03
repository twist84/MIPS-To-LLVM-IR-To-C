#!/usr/bin/env python3
"""Exercise real VU1 native dispatch, ordinary SIMD multiply and exceptional fallback."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--policy", choices=("native-mul", "native-mul-add"), default="native-mul")
    args = parser.parse_args()
    build = args.build_dir.resolve(strict=True)
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    manifest = json.loads(args.manifest.read_text())
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    fixture = build / "ee_vu1_aot_fixture"
    recomp = build / "vu1_recomp"
    if (manifest["runtime_revision"] != revision or digest(fixture) != manifest["vu1_fixture_sha256"] or
            digest(recomp) != manifest["vu1_recomp_sha256"]):
        raise ValueError("directed VU1 fixture provenance differs")
    def execute(kind):
        prefix = "shortcut" if kind == "mul" else "shortcut-add"
        folder = out / kind
        folder.mkdir()
        capture, native = folder / "capture", folder / "native"
        subprocess.run([str(fixture), prefix + "-capture", str(capture)], check=True)
        if len(list(capture.glob("*.bin"))) != 1:
            raise ValueError("expected one directed VU1 capture")
        cmd = [sys.executable, str(ROOT / "tools_r5900/build_vu1_aot.py"),
               "--build-dir", str(build), "--capture", str(capture), "--out", str(native),
               "--jobs", "1", "--native-mul", "--shortcut-profile"]
        if args.policy == "native-mul-add":
            cmd.append("--native-add")
        subprocess.run(cmd, check=True)
        log = subprocess.run([str(fixture), prefix + "-run", str(native)], capture_output=True, text=True)
        (folder / "fixture.stdout.log").write_text(log.stdout)
        (folder / "fixture.stderr.log").write_text(log.stderr)
        print(log.stdout, end="")
        print(log.stderr, end="", file=sys.stderr)
        log.check_returncode()
        prefix = "VU1 shortcut fixture profile: "
        profiles = [json.loads(line[len(prefix):]) for line in log.stdout.splitlines() if line.startswith(prefix)]
        if len(profiles) != 1:
            raise ValueError("missing directed VU1 profile")
        profile = profiles[0]
        rows = profile["program_profiles"]
        pairs = 4 if kind == "mul" else 6
        if (profile["programs"] != 1 or profile["native_runs"] != 2 or profile["native_pairs"] != pairs or
                profile["interpreter_fallbacks"] != 0 or len(rows) != 1 or
                rows[0]["native_runs"] != 2 or rows[0]["native_pairs"] != pairs):
            raise ValueError("directed native dispatch did not execute two complete runs")
        if kind == "mul":
            counts = rows[0]["vu_shortcut_profile"]
            expected = {"vector_mul_calls": 2, "host_mul_calls": 1, "exact_fallback_calls": 1}
        else:
            counts = rows[0]["vu_add_shortcut_profile"]
            expected = {"vector_add_calls": 4, "host_add_calls": 2, "exact_add_fallback_calls": 2}
        if counts != expected:
            raise ValueError("ordinary and exceptional arithmetic branches were not both exercised")
        return {"native_pairs": pairs, "native_runs": 2, **counts}

    proof = {"runtime_revision": revision, "vu1_recomp_sha256": digest(recomp),
             "vu1_fixture_sha256": digest(fixture), "policy": args.policy, **execute("mul")}
    if args.policy == "native-mul-add":
        proof["add"] = execute("add")
    (out / "proof.json").write_text(json.dumps(proof, indent=2) + "\n")
    print("Directed VU1 native arithmetic and exceptional fallback: PASS")


if __name__ == "__main__":
    main()
