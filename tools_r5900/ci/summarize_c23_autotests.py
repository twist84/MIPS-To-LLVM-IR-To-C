#!/usr/bin/env python3
"""Combine strict native/C23 comparison receipts without accepting partial coverage."""
import argparse
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from run_ps2autotests import MANIFEST, select_tests

COUNT_KEYS = ("native_expected", "c23_expected", "backend_equal")


def combine(reports, expected_names):
    rows = {}
    identity = None
    for report in reports:
        if identity is None:
            identity = report["identity"]
        elif identity != report["identity"]:
            raise ValueError("inconsistent shard identity")
        results = report["results"]
        if not results or report["selected"] != len(results):
            raise ValueError("invalid shard inventory size")
        for key in COUNT_KEYS:
            if report["counts"][key] != sum(row[key] is True for row in results):
                raise ValueError(f"inconsistent shard count: {key}")
        for row in results:
            name = row["name"]
            if name in rows:
                raise ValueError(f"duplicate comparison: {name}")
            rows[name] = row
    if set(rows) != set(expected_names):
        raise ValueError(f"comparison inventory mismatch: missing={sorted(set(expected_names) - set(rows))}, "
                         f"unexpected={sorted(set(rows) - set(expected_names))}")
    ordered = [rows[name] for name in expected_names]
    return {"identity": identity, "selected": len(ordered),
            "counts": {key: sum(row[key] is True for row in ordered) for key in COUNT_KEYS},
            "results": ordered}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reports", type=Path)
    parser.add_argument("patterns", nargs="*")
    parser.add_argument("--expect", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_intermixed_args()
    try:
        manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
        selected = select_tests(manifest["tests"], args.patterns)
        names = [case["name"] for case in selected]
        if len(names) != args.expect or args.expect <= 0:
            raise ValueError("manifest selection does not match expected count")
        paths = sorted(args.reports.rglob("autotest-comparison.json"))
        result = combine([json.loads(path.read_text(encoding="utf-8")) for path in paths], names)
        identity = result["identity"]
        if identity["reference_revision"] != manifest["revision"] or identity["suite_total"] != len(manifest["tests"]):
            raise ValueError("comparison reference identity does not match manifest")
        by_name = {case["name"]: case for case in selected}
        for row in result["results"]:
            case = by_name[row["name"]]
            if (row["elf_blob"] != case["elf"]["git_blob"] or
                    row["expected_blob"] != case["expected"]["git_blob"] or
                    row["reference_revision"] != manifest["revision"]):
                raise ValueError(f"{row['name']}: comparison reference blobs do not match manifest")
        with args.output.open("x", encoding="utf-8") as stream:
            json.dump(result, stream, indent=2)
            stream.write("\n")
    except (OSError, ValueError, TypeError, KeyError) as error:
        print(f"Autotest aggregation refused: {error}", file=sys.stderr)
        return 2
    for key, count in result["counts"].items():
        print(f"{key}: {count}/{args.expect}")
    return 0 if all(count == args.expect for count in result["counts"].values()) else 1


if __name__ == "__main__":
    raise SystemExit(main())
