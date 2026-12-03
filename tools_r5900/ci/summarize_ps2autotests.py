#!/usr/bin/env python3
"""Combine the six independent original ELF reports without changing judgement."""
import argparse
from collections import Counter
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STATUSES = ("PASS", "DIFF", "INCOMPLETE", "NO_OUTPUT", "ERROR")


def combine(reports, manifest):
    expected = [test["name"] for test in manifest["tests"]]
    results = {}
    provenance = None
    for report in reports:
        identity = (report["runtime_revision"], report["reference_revision"],
                    report["native_tool_sha256"], report.get("vu1_policy", "reference"),
                    report.get("vu1_recomp_sha256"))
        if identity[1] != manifest["revision"] or report["suite_total"] != len(expected):
            raise ValueError("unexpected reference revision or inventory")
        if provenance is not None and identity != provenance:
            raise ValueError("inconsistent runtime revision or native tool hashes")
        provenance = identity
        if report["selected"] != len(report["results"]):
            raise ValueError("inconsistent shard selected count")
        for result in report["results"]:
            name = result["name"]
            if name not in expected or name in results:
                raise ValueError(f"unknown or duplicate result: {name}")
            if result["status"] not in STATUSES:
                raise ValueError(f"unknown status: {name}")
            results[name] = result
    missing = [name for name in expected if name not in results]
    if missing:
        raise ValueError("missing original tests: " + ", ".join(missing))
    ordered = [results[name] for name in expected]
    totals = Counter(result["status"] for result in ordered)
    coverage = {key: sum(result.get("vu1_coverage", {}).get(key, 0) for result in ordered)
                for key in ("captures", "compiled", "native_pairs", "vector_mul_calls",
                            "host_mul_calls", "exact_fallback_calls")}
    if provenance[3] != "reference":
        if not provenance[4] or any(result.get("vu1_policy") != provenance[3] or
                                   "vu1_coverage" not in result for result in ordered if result["status"] == "PASS"):
            raise ValueError("missing native VU1 policy provenance or coverage")
    return {"runtime_revision": provenance[0], "reference_revision": provenance[1],
            "vu1_policy": provenance[3], "vu1_recomp_sha256": provenance[4], "vu1_coverage": coverage,
            "native_tool_sha256": provenance[2], "suite_total": len(expected),
            "selected": len(ordered),
            "counts": {status: totals[status] for status in STATUSES},
            "results": ordered}


def markdown(summary):
    counts = summary["counts"]
    total = summary["suite_total"]
    rows = ["# Original ps2autotests — full suite", "",
            f"Revision: `{summary['runtime_revision']}`", "",
            f"VU1 policy: {summary['vu1_policy']}; coverage: {summary['vu1_coverage']}", "",
            f"**{counts['PASS']}/{total} exact transcripts "
            f"({100 * counts['PASS'] / total:.2f}%)**", "",
            " | ".join(f"{status}: {counts[status]}" for status in STATUSES), "",
            "| Test | Status | Stop | PC | Dispatches |",
            "|---|---|---|---|---:|"]
    for result in summary["results"]:
        pc = result.get("final_pc")
        pc = f"0x{pc:08x}" if isinstance(pc, int) else (pc or "-")
        rows.append(f"| {result['name']} | {result['status']} | "
                    f"{result.get('exit_name') or '-'} | {pc} | "
                    f"{result.get('dispatches', '-')} |")
    return "\n".join(rows) + "\n"


def all_pass(summary):
    return (summary["selected"] == summary["suite_total"] and
            summary["counts"]["PASS"] == summary["suite_total"] and
            all(summary["counts"][status] == 0 for status in STATUSES if status != "PASS"))


def native_mul_covered(summary):
    coverage = summary["vu1_coverage"]
    return (summary["vu1_policy"] == "native-mul" and coverage["native_pairs"] > 0 and
            coverage["host_mul_calls"] > 0 and
            coverage["vector_mul_calls"] == coverage["host_mul_calls"] + coverage["exact_fallback_calls"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reports", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--require-pass", action="store_true", help="fail unless every original transcript passes")
    parser.add_argument("--require-native-mul", action="store_true", help="require actual native multiply execution")
    args = parser.parse_args()
    manifest = json.loads((ROOT / "tools_r5900/ps2autotests_manifest.json").read_text())
    reports = [json.loads(path.read_text()) for path in
               sorted(args.reports.rglob("summary.json"))]
    summary = combine(reports, manifest)
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    rendered = markdown(summary)
    (args.output / "summary.md").write_text(rendered)
    print(rendered)
    if args.require_native_mul and not native_mul_covered(summary):
        print("Native VU1 host multiply coverage missing: candidate is not validated.")
        return 1
    return 1 if args.require_pass and not all_pass(summary) else 0


if __name__ == "__main__":
    raise SystemExit(main())
