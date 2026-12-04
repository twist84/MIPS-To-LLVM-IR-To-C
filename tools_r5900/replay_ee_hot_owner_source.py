#!/usr/bin/env python3
"""P30: export the authenticated late-combat hot-owner IR/native source inventory.

Read-only diagnostic; no compilation, linking, guest execution or changes to
production inventories. Static operation counts are not dynamic costs.
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

import ee_late_profile as late
import ee_transfer_replay as feedback
import ee_replay_targets as targets
import replay_ps2_patch_host_pgo as host
from build_ps2_patch_objects import select_reusable

P29_SHA = "39f3f1e5f5cccb925fa9e11b675e9cc2238c3282caaa84e507118aa0d1433780"
P29_SOURCE = {"parent": "2fb1f0be7d5530150a681e920916cc13ec1b2075",
              "r5900": "55702b01b01f0b9f3b8d467a7bb10799eea68a8b"}
require, digest = feedback.require, feedback.digest


def select_targets(ranked):
    """Union of top 20 residual boundary owners and top 10 non-idle owners."""
    valid = [r for r in ranked if r["owner"] and r["module"] != "unresolved"]
    require(len(valid) >= 20 and len({r["owner"] for r in valid}) == len(valid),
            "insufficient or ambiguous owner inventory")
    remaining = sorted(valid, key=lambda r: (-r["mean_remaining_ns"], r["owner"], r["module"]))[:20]
    work = sorted(valid, key=lambda r: (-sum(r["non_idle_instructions"]), r["owner"], r["module"]))[:10]
    selected = {}
    for rank, group in (("remaining_rank", remaining), ("work_rank", work)):
        for index, row in enumerate(group, 1):
            selected.setdefault(row["owner"], dict(row))[rank] = index
    return list(selected.values())


def inspect_ir(source, symbol):
    """Count direct architectural GPR accesses in the public guest entry.

    The helper bodies are excluded. This intentionally does not claim to
    identify all accesses through aliases, helper calls or dynamic pointers.
    """
    match = re.search(r"(?m)^define [^\n]*@" + re.escape(symbol) +
                      r"\([^\n]*\)[^\n]*\{\n(.*?)^\}", source, re.S | re.M)
    require(match is not None, "missing native guest function: " + symbol)
    body = match.group(1)
    pointers = {}
    for m in re.finditer(
            r"(?m)^\s*(%[\w.]+) = getelementptr(?: inbounds)? %ee_cpu_state, ptr %cpu,"
            r" i32 0, i32 0, i32 (\d+), i32 ([01])\s*$", body):
        pointers[m.group(1)] = (int(m.group(2)), int(m.group(3)))
    loads, stores = Counter(), Counter()
    for line in body.splitlines():
        if re.search(r"\bload i64, ptr ", line):
            p = re.search(r"\bload i64, ptr (%[\w.]+)(?:\s|,|$)", line)
            if p and p[1] in pointers:
                loads[pointers[p[1]]] += 1
        elif re.search(r"^\s*store i64 ", line):
            p = re.search(r", ptr (%[\w.]+)(?:\s|,|$)", line)
            if p and p[1] in pointers:
                stores[pointers[p[1]]] += 1
    calls = Counter(re.findall(r"\bcall\b[^\n@]*@([\w.]+)\(", body))
    opcodes = Counter(re.findall(r"(?m)^\s*;\s*0x[0-9a-fA-F]+:\s+([\w.]+)", body))
    return {"body_bytes": len(body.encode("utf-8")),
            "gpr_direct_loads": sum(loads.values()), "gpr_direct_stores": sum(stores.values()),
            "gpr_accesses": [{"register": reg, "lane": lane, "loads": loads[(reg, lane)],
                              "stores": stores[(reg, lane)]}
                             for reg, lane in sorted(set(loads) | set(stores))],
            "direct_calls": dict(sorted(calls.items())),
            "guest_opcode_comments": dict(sorted(opcodes.items())),
            "llvm_labels": len(re.findall(r"(?m)^[\w.]+:\s*$", body))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p29-prior", "generation", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    report = {"schema": "ee-hot-owner-source-v1", "error": None, "rows": [],
              "diagnostic_only": True, "performance_accepted": False,
              "source_is_pre_pgo_matched_ir": True}
    created = False
    try:
        for key, value in vars(args).items():
            setattr(args, key, value.resolve(strict=key != "out"))
        require(not args.out.is_relative_to(args.generation) and
                not args.generation.is_relative_to(args.out) and
                not Path(str(args.out) + ".zip").exists(), "use a fresh separate output directory")
        args.out.mkdir(parents=True, exist_ok=False)
        created = True
        root = Path(__file__).resolve().parents[1]
        source = host.git_identity(root)
        report.update(source=source, p29_sha256=P29_SHA)
        require(digest(args.p29_prior) == P29_SHA, "P29 archive identity differs")
        with zipfile.ZipFile(args.p29_prior) as archive:
            names = archive.namelist()
            require(len(names) == len(set(names)) == 16 and archive.testzip() is None,
                    "P29 archive integrity differs")
            prior = json.loads(archive.read("relaxed-runtime.json"))
            require(prior["source"] == P29_SOURCE and prior["error"] is None and
                    prior["p20_prior_sha256"] == feedback.P20_SHA and
                    prior["p28_prior_sha256"] == late.P28_SHA,
                    "P29 provenance differs")
            auth = prior["authentication"]
            generation = args.generation
            comparison = generation / "matched-comparison.json"
            require(digest(comparison) == auth["ownership"]["comparison_sha256"],
                    "matched comparison differs from P29")
            matched = json.loads(comparison.read_text(encoding="utf-8"))
            arm = matched["arms"]["projected"]
            require(matched["key"] == auth["ownership"]["generation"] and
                    matched["complete"] is True and matched["native"]["complete"] is True and
                    matched["native"]["sample_unchanged"] is None, "incomplete matched generation")
            meta_path = generation / "projected" / "ir" / "ee_functions.json"
            objects = generation / "projected" / "objects"
            manifest_path = objects / "objects.json"
            require(digest(meta_path) == arm["metadata_sha256"] == auth["projected_metadata_sha256"] and
                    digest(manifest_path) == matched["native"]["manifest_sha256"]["projected"],
                    "matched projected receipts differ")
            meta = json.loads(meta_path.read_text(encoding="utf-8"))
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            owners = late.owner_index(meta)
            profiles = []
            runs = prior["late_profile_runs"]
            require([r["arm"] for r in runs] == ["profile-1", "profile-2"], "P29 run identities differ")
            evidence = args.out / "evidence"
            evidence.mkdir()
            for row in runs:
                require(row["exact"] and row["returncode"] == 4 and row["fields"] == 2508 and
                        row["instruction_attempts"] == 12137370490 and
                        all(row["comparison_to_p20"][key] for key in
                            ("guest_report_match", "trace_match", "raw_image_match", "activation_match")),
                        "P29 exact gates incomplete")
                folder = row["folder"]
                for name, key in (("report.json", "report_sha256"), ("gs-webgpu.ppm", "raw_sha256"),
                                  ("gs-webgpu-display.ppm", "display_sha256")):
                    require(targets.sha(archive.read(folder + "/" + name)) == row[key],
                            "P29 raw artifact differs")
                require(targets.trace(archive.read(folder + "/stdout.log")) == row["trace"],
                        "P29 raw trace differs")
                path = evidence / (folder + ".csv")
                path.write_bytes(archive.read(folder + "/report.json.pc-profile.csv"))
                parsed = late.parse_profile(path, archive.read(folder + "/stderr.log").decode(
                    "utf-8", errors="replace"), owners, nested_enabled=True)
                require(parsed == row["profile"] and parsed["count_identity"] == prior["p28_count_identity"],
                        "P29 profile or count identity differs")
                profiles.append(parsed)
            ranked = late.aggregate(profiles)
            require(ranked == prior["ranked_late_owners"], "P29 recomputed owner ranking differs")
            selected = select_targets(ranked)
            require(len(selected) == 21, "P30 target union differs")
            names = {row["module"] for row in selected}
            functions = {fn["ir_path"]: fn for fn in meta["functions"] if fn["ir_path"] in names}
            require(len(functions) == len(names) == len(selected), "P30 metadata owner set differs")
            hashes = {name: arm["ir_sha256"][name] for name in names}
            records, misses = select_reusable(manifest, arm["ir_sha256"], hashes, objects,
                                               matched["native"]["target"])
            require(not misses and set(records) == names, "P30 object provenance differs")
            (args.out / "ir").mkdir()
            (args.out / "objects").mkdir()
            receipt_paths = {"matched-comparison.json": comparison,
                             "ee_functions.json": meta_path, "objects.json": manifest_path}
            report["retained_receipts"] = {}
            for name, path in receipt_paths.items():
                dest = evidence / name
                shutil.copyfile(path, dest)
                report["retained_receipts"][name] = digest(dest)
            for row in selected:
                name = row["module"]
                fn = functions[name]
                require(Path(name).name == name and name.endswith(".ll") and
                        late.parse_u32(fn["vaddr"]) == row["owner"],
                        "P30 selected owner metadata differs")
                ir = meta_path.parent / name
                obj = objects / records[name]["object"]
                require(ir.resolve(strict=True) == ir and obj.resolve(strict=True) == obj,
                        "redirected P30 source or object")
                raw = ir.read_bytes()
                require(targets.sha(raw) == hashes[name], "P30 IR digest differs: " + name)
                (args.out / "ir" / name).write_bytes(raw)
                output = args.out / "objects" / obj.name
                shutil.copyfile(obj, output)
                require(digest(output) == records[name]["sha256"] and
                        output.stat().st_size == records[name]["size_bytes"], "P30 object copy differs")
                report["rows"].append(dict(row, metadata=fn, ir_sha256=hashes[name],
                    ir_bytes=len(raw), object_sha256=records[name]["sha256"],
                    object_bytes=output.stat().st_size, object_name=obj.name,
                    static=inspect_ir(raw.decode("utf-8"), fn["host_symbol"])))
                print("P30 exported", name, flush=True)
            report["selected_remaining_share"] = (sum(r["mean_remaining_ns"] for r in selected) /
                                                  sum(r["mean_remaining_ns"] for r in ranked))
            report["selected_non_idle_share"] = (sum(sum(r["non_idle_instructions"]) for r in selected) /
                                                 sum(sum(r["non_idle_instructions"]) for r in ranked))
            require(host.git_identity(root) == source and digest(args.p29_prior) == P29_SHA and
                    all(digest(p) == report["retained_receipts"][name] for name, p in receipt_paths.items()) and
                    all(digest(meta_path.parent / row["module"]) == row["ir_sha256"] and
                        digest(objects / row["object_name"]) == row["object_sha256"]
                        for row in report["rows"]), "P30 input changed")
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, StopIteration,
            subprocess.SubprocessError, zipfile.BadZipFile) as error:
        report["error"] = str(error)
        print("P30 source audit stopped:", error, flush=True)
    finally:
        if created:
            (args.out / "ee-hot-owner-source.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
            with zipfile.ZipFile(str(args.out) + ".zip", "x", zipfile.ZIP_DEFLATED,
                                 compresslevel=3) as archive:
                for path in sorted(args.out.rglob("*")):
                    if path.is_file():
                        archive.write(path, path.relative_to(args.out))
            print("Replay archive:", str(args.out) + ".zip", flush=True)
    return 1 if report["error"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
