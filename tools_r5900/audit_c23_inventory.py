#!/usr/bin/env python3
"""Audit every emitted LLVM module in explicit inventories, without modifying them."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import time


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def discover(groups):
    rows = {}
    seen = set()
    for name, directory in groups.items():
        if not directory.is_dir():
            raise ValueError(f"not an inventory directory: {directory}")
        count = 0
        for path in sorted(directory.rglob("*")):
            if path.is_symlink():
                raise ValueError(f"symlink in inventory: {path}")
            if not path.is_file() or path.suffix not in (".ll", ".bc"):
                continue
            if path in seen:
                raise ValueError(f"overlapping inventories: {path}")
            seen.add(path)
            relative = path.relative_to(directory).as_posix()
            rows[(name, relative)] = (path, digest(path), path.stat().st_size)
            count += 1
        if not count:
            raise ValueError(f"empty inventory: {name}")
    return rows


def measure(command, log, timeout):
    # GNU time reports the maximum RSS of each compiler subprocess, not
    # total concurrent process memory. Use one separate result per stage.
    timing = log.with_suffix(".rss")
    start = time.monotonic()
    with subprocess.Popen(
            ["/usr/bin/time", "-f", "%M", "-o", str(timing), "--",
             *map(str, command)], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, errors="replace", start_new_session=True) as process:
        try:
            stdout, stderr = process.communicate(timeout=timeout)
            code = process.returncode
        except subprocess.TimeoutExpired:
            # Kill the timing wrapper AND its compiler/driver descendants.
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            stdout, stderr = process.communicate()
            code = 124
            stderr += "\nAudit stage timed out"
    elapsed = time.monotonic() - start
    log.write_text(stdout + "\n--- stderr ---\n" + stderr, encoding="utf-8")
    rss = None
    if timing.is_file():
        values = timing.read_text().splitlines()
        if values and values[-1].isdigit():
            rss = int(values[-1])
    return {"exit_code": code, "seconds": elapsed, "peak_rss_kib": rss}, stdout, stderr


def audit_module(task, out, converter, clang, flags, timeout):
    (group, relative), (source, sha, size) = task
    # Preserve original suffix in the artifact key (a.ll and a.bc can coexist).
    target = out / "modules" / group / relative
    target.mkdir(parents=True)
    row = {"group": group, "module": relative, "ir_sha256": sha, "ir_bytes": size,
           "counts": {}, "stages": {}, "c_bytes": None,
           "native_object_bytes": None, "c23_object_bytes": None}
    def stage(name, command):
        metrics, stdout, stderr = measure(command, target / (name + ".log"), timeout)
        row["stages"][name] = metrics
        return metrics["exit_code"], stdout, stderr

    code, stdout, stderr = stage("inventory", [converter, "--inventory", source])
    if code:
        row["status"] = "invalid_ir_or_inventory_failure"
        row["first_blocker"] = stderr.strip().replace(str(source), "<module>")
        return row
    row["counts"] = {key: int(value) for key, value in
                     (line.split("\t") for line in stdout.splitlines())}
    if row["counts"].get("modules") != 1:
        raise ValueError(f"invalid inventory count: {source}")
    native = target / "native.o"
    c_source = target / "generated.c"
    obj = target / "c23.o"
    native_code, _, native_error = stage("native_compile", [clang, *flags, "-c", source, "-o", native])
    if not native_code and native.is_file():
        row["native_object_bytes"] = native.stat().st_size
    else:
        row["native_error"] = native_error.strip()
    code, _, stderr = stage("convert", [converter, source, c_source])
    if code:
        row["status"] = "conversion_failed"
        row["first_blocker"] = stderr.strip().removeprefix(str(source) + ": ")
        # Refuse to compile any partial output after a failed conversion.
        row["partial_c_output"] = c_source.exists()
        return row
    if not c_source.is_file():
        row["status"] = "missing_c_output"
        row["first_blocker"] = "converter succeeded without producing C"
        return row
    row["c_bytes"] = c_source.stat().st_size
    code, _, stderr = stage("c23_compile", [clang, *flags, "-std=c23", "-c", c_source, "-o", obj])
    if code or not obj.is_file():
        row["status"] = "c23_compile_failed"
        row["first_blocker"] = stderr.strip().replace(str(c_source), "<generated.c>")
        return row
    row["c23_object_bytes"] = obj.stat().st_size
    row["status"] = "passed" if row["native_object_bytes"] is not None else "native_compile_failed"
    if row["status"] != "passed":
        row["first_blocker"] = native_error.strip().replace(str(source), "<module>")
    return row


def summarize(rows):
    matched = [row for row in rows if row["status"] == "passed"]
    counts = Counter()
    blockers = Counter()
    stages = {}
    for row in rows:
        counts.update(row["counts"])
        if row["status"] != "passed":
            blockers[(row["status"], row.get("first_blocker", "").split("\n")[0])] += 1
        for name, metrics in row["stages"].items():
            entry = stages.setdefault(name, {"attempts": 0, "seconds_sum": 0.0, "peak_rss_kib_max": None})
            entry["attempts"] += 1
            entry["seconds_sum"] += metrics["seconds"]
            rss = metrics["peak_rss_kib"]
            if rss is not None:
                entry["peak_rss_kib_max"] = max(entry["peak_rss_kib_max"] or 0, rss)
    return {"modules": len(rows), "passed": len(matched),
            "statuses": dict(sorted(Counter(row["status"] for row in rows).items())),
            "ir_counts": dict(sorted(counts.items())),
            "first_blockers": [{"status": status, "diagnostic": diagnostic, "modules": count}
                               for (status, diagnostic), count in sorted(blockers.items())],
            "stage_metrics": stages,
            "matched_bytes": {key: sum(row[key] for row in matched) for key in
                              ("ir_bytes", "c_bytes", "native_object_bytes", "c23_object_bytes")}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inventory", action="append", required=True, metavar="NAME=DIRECTORY")
    parser.add_argument("--llvm-to-c", required=True, type=Path)
    parser.add_argument("--clang", required=True)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--opt", type=int, choices=range(4), default=2)
    parser.add_argument("--jobs", type=int, choices=range(1, 33), default=2)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--expect-modules", type=int,
                        help="Require an independently established module count")
    args = parser.parse_args()
    try:
        if sys.platform != "linux" or not Path("/usr/bin/time").is_file():
            raise ValueError("audit requires Linux and GNU time")
        if args.timeout < 1:
            raise ValueError("timeout must be positive")
        converter = args.llvm_to_c.resolve(strict=True)
        compiler = shutil.which(args.clang)
        if not compiler:
            raise ValueError("Clang executable not found")
        clang = Path(compiler).absolute()
        groups = {}
        for spec in args.inventory:
            name, sep, directory = spec.partition("=")
            if not sep or not re.fullmatch(r"[A-Za-z0-9_-]+", name) or name in groups:
                raise ValueError(f"invalid or duplicate inventory: {spec}")
            groups[name] = Path(directory).resolve(strict=True)
        output = args.out.resolve()
        if args.out.is_symlink() or output.exists():
            raise ValueError("audit output must be fresh")
        for directory in groups.values():
            if output.is_relative_to(directory) or directory.is_relative_to(output):
                raise ValueError("audit output must be separate from inputs")
        before = discover(groups)
        if args.expect_modules is not None and len(before) != args.expect_modules:
            raise ValueError(f"expected {args.expect_modules} modules, found {len(before)}")
        target = subprocess.check_output([str(clang), "-dumpmachine"], text=True).strip()
        flags = [f"--target={target}", f"-O{args.opt}", "-fPIC", "-Wno-override-module"]
        tools = {"converter_sha256": digest(converter), "clang_sha256": digest(clang),
                 "clang_version": subprocess.check_output([str(clang), "--version"], text=True),
                 "flags": flags}
        output.mkdir(parents=True)
        start = time.monotonic()
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            rows = list(pool.map(lambda task: audit_module(task, output, converter, clang, flags,
                                                          args.timeout), sorted(before.items())))
        unchanged = before == discover(groups) and tools["converter_sha256"] == digest(converter) and tools["clang_sha256"] == digest(clang)
        summary = summarize(rows)
        report = {"schema": "llvm-to-c-inventory-audit-v1", "tools": tools, "jobs": args.jobs,
                  "wall_seconds": time.monotonic() - start, "inputs_unchanged": unchanged,
                  "summary": summary, "groups": {name: summarize([row for row in rows if row["group"] == name])
                                                for name in groups}, "modules": rows,
                  "limitations": ["native reference uses Clang on original LLVM IR",
                                  "object sizes exclude final linking",
                                  "peak RSS is per subprocess, not concurrent total",
                                  "first rejection per module is not an exhaustive unsupported-operation count"]}
        (output / "inventory.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"LLVM-to-C audit: {summary['passed']}/{summary['modules']} passed; "
              f"inputs unchanged={unchanged}; report={output / 'inventory.json'}")
        return 0 if unchanged and summary["passed"] == summary["modules"] else 1
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
        print(f"LLVM-to-C audit refused: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
