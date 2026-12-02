#!/usr/bin/env python3
"""Compare original autotest suite receipts and marker-delimited output."""
import argparse
import json
from pathlib import Path
import sys

from run_ps2autotests import blob_hash, judge


def suite(directory, backend):
    summaries = sorted(directory.glob("runs/*/summary.json"))
    if len(summaries) != 1:
        raise ValueError(f"expected exactly one {backend} suite receipt in {directory}")
    path = summaries[0]
    data = json.loads(path.read_text(encoding="utf-8"))
    if data["backend"] != backend:
        raise ValueError(f"wrong backend in {path}")
    results = {row["name"]: row for row in data["results"]}
    if len(results) != len(data["results"]) or len(results) != data["selected"]:
        raise ValueError(f"incomplete or duplicate inventory in {path}")
    return path.parent, data, results


def compare(native_dir, c23_dir, expected_count):
    native_path, native, left = suite(native_dir, "native")
    c23_path, c23, right = suite(c23_dir, "c23")
    for key in ("runtime_revision", "native_tool_sha256", "reference_revision", "suite_total"):
        if native[key] != c23[key]:
            raise ValueError(f"backend suite identity differs: {key}")
    if (native["backend_identity"]["optimization_level"] !=
            c23["backend_identity"]["optimization_level"]):
        raise ValueError("backend optimization levels differ")
    if left.keys() != right.keys() or len(left) != expected_count:
        raise ValueError("backend selections do not match the requested inventory")
    rows = []
    for name, n in left.items():
        c = right[name]
        for key in ("elf_blob", "expected_blob", "reference_revision"):
            if n[key] != c[key]:
                raise ValueError(f"{name}: reference identity differs: {key}")
        outputs = []
        for path, receipt in ((native_path, n), (c23_path, c)):
            reference = path / name / "expected.out"
            output = path / name / "test.out"
            if reference.is_file() and blob_hash(reference.read_bytes()) != receipt["expected_blob"]:
                raise ValueError(f"{name}: expected output blob mismatch")
            if not reference.is_file() or not output.is_file():
                outputs.append((None, False))
                continue
            actual = output.read_bytes()
            status, _, _ = judge(reference.read_bytes(), actual)
            outputs.append((actual, status == "PASS" and receipt["status"] == "PASS"))
        n_out, n_pass = outputs[0]
        c_out, c_pass = outputs[1]
        c_pass = c_pass and c.get("c23_backend_started") is True
        equal = n_out is not None and c_out is not None and n_out == c_out
        difference = None
        if n_out is not None and c_out is not None and not equal:
            difference = next((i for i, (a, b) in enumerate(zip(n_out, c_out))
                               if a != b), min(len(n_out), len(c_out)))
        rows.append({"name": name, "elf_blob": n["elf_blob"], "expected_blob": n["expected_blob"],
                     "reference_revision": n["reference_revision"],
                     "native_expected": n_pass, "c23_expected": c_pass,
                     "backend_equal": equal, "first_different_byte": difference,
                     "native_status": n["status"], "c23_status": c["status"],
                     "native_exit": n.get("runner_exit_code"),
                     "c23_exit": c.get("runner_exit_code"),
                     "c23_failure_stage": c.get("failure_stage")})
    counts = {key: sum(row[key] for row in rows)
              for key in ("native_expected", "c23_expected", "backend_equal")}
    identity = {key: native[key] for key in
                ("runtime_revision", "native_tool_sha256", "reference_revision", "suite_total")}
    # Include the complete compiler identity in receipts. PATH is runner-local
    # and does not identify the compiler or its selected headers.
    identity["c23_backend_identity"] = {
        key: value for key, value in c23["backend_identity"].items()
        if key != "compiler_environment"
    }
    identity["compiler_environment"] = {
        key: value for key, value in c23["backend_identity"].get("compiler_environment", {}).items()
        if key != "PATH"
    }
    return {"identity": identity, "selected": expected_count, "counts": counts, "results": rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native", type=Path, required=True)
    parser.add_argument("--c23", type=Path, required=True)
    parser.add_argument("--expect", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--failure-log-lines", type=int, default=0)
    args = parser.parse_args()
    if args.expect <= 0 or not 0 <= args.failure_log_lines <= 200:
        parser.error("--expect must be positive and --failure-log-lines in 0..200")
    try:
        result = compare(args.native, args.c23, args.expect)
        with args.output.open("x", encoding="utf-8") as stream:
            json.dump(result, stream, indent=2)
            stream.write("\n")
    except (OSError, ValueError, TypeError, KeyError) as error:
        print(f"Autotest comparison refused: {error}", file=sys.stderr)
        return 2
    for key, count in result["counts"].items():
        print(f"{key}: {count}/{args.expect}")
    for row in result["results"]:
        if not all(row[key] for key in result["counts"]):
            print(row)
            if args.failure_log_lines:
                for backend, directory in (("native", args.native), ("c23", args.c23)):
                    if row[f"{backend}_expected"] and row["backend_equal"]:
                        continue
                    path = next(directory.glob("runs/*")) / row["name"] / "run.log"
                    if path.is_file():
                        lines = path.read_bytes().decode("utf-8", errors="replace").splitlines()
                        # Avoid echoing arbitrary guest output as workflow commands.
                        print(f"--- {backend} {row['name']} log tail ---")
                        for line in lines[-args.failure_log_lines:]:
                            print("  " + line[:2000])
    return 0 if all(count == args.expect for count in result["counts"].values()) else 1


if __name__ == "__main__":
    raise SystemExit(main())
