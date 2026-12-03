#!/usr/bin/env python3
"""Audit or explicitly project selected PNACH words into a separate ELF."""
import argparse
from dataclasses import asdict
import hashlib
import json
from pathlib import Path
import shutil
import sys

from r5900_layout import GENERATED_DIR, RUNTIME_DIR, WORKSPACE_DIR, pcsx2_crc

sys.path.insert(0, str(WORKSPACE_DIR))
from common.elf_patch_projection import analyze_projection, project_words, normalize_executable_writes
from common.ps2_patches import discover_pnach, parse_pnach, select_groups


def identity(data):
    return {"crc": f"{pcsx2_crc(data):08X}",
            "sha256": hashlib.sha256(data).hexdigest(), "size": len(data)}


def projection_report(data, patch, groups, *, normalize=False, project=False):
    selected = select_groups(patch, groups)
    writes, spans = normalize_executable_writes(data, selected) if normalize else (selected, [])
    rows = analyze_projection(data, writes)
    report = {"schema": "ps2-static-patch-projection-v2" if normalize else "ps2-static-patch-projection-v1",
              "original_elf": identity(data), "patch_sha256": patch.sha256,
              "groups": [g.name for g in patch.groups if g.name in groups],
              "writes": rows, "projectable": all(r["status"] == "file_backed" for r in rows),
              "projected": project, "runtime_timing_implemented": False}
    if normalize:
        report.update(source_writes=[asdict(write) for write in selected], executable_spans=spans)
    projected = None
    if project:
        projected, _ = project_words(data, writes)
        report["projected_elf"] = identity(projected)
    return report, projected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--group", action="append", required=True)
    parser.add_argument("--out", type=Path, help="Fresh directory for patched.elf and projection.json")
    parser.add_argument("--normalize-executable", action="store_true",
                        help="Explicitly normalize typed executable byte spans for offline compilation")
    parser.add_argument("--static-projection", action="store_true",
                        help="Explicitly acknowledge offline projection, not PNACH timing")
    args = parser.parse_args()
    try:
        if bool(args.out) != args.static_projection:
            raise ValueError("--out and --static-projection must be used together")
        elf = args.elf.resolve(strict=True)
        data = elf.read_bytes()
        original = identity(data)
        path = discover_pnach(args.patch_dir, original["crc"])
        if path is None:
            raise ValueError("no CRC-matched PNACH")
        patch_data = path.read_bytes()
        patch = parse_pnach(patch_data)
        report, projected = projection_report(data, patch, args.group,
                                              normalize=args.normalize_executable, project=args.out is not None)
        if args.out is not None:
            out = args.out.resolve()
            if out.exists() or args.out.is_symlink():
                raise ValueError("output must be a fresh directory")
            for root in (elf.parent, args.patch_dir.resolve(), GENERATED_DIR.resolve()):
                if out == root or root in out.parents or out in root.parents:
                    raise ValueError("output overlaps source, patch directory or generated cache")
            if elf.read_bytes() != data or path.read_bytes() != patch_data:
                raise ValueError("input changed during projection")
            out.mkdir(parents=True, exist_ok=False)
            try:
                with (out / "patched.elf").open("xb") as stream:
                    stream.write(projected)
                with (out / "projection.json").open("x", encoding="utf-8") as stream:
                    json.dump(report, stream, indent=2)
                    stream.write("\n")
            except BaseException:
                shutil.rmtree(out)
                raise
        print(json.dumps(report, indent=2))
        return 0 if report["projectable"] else 1
    except (OSError, ValueError) as error:
        parser.exit(1, f"Patch projection refused: {error}\n")


if __name__ == "__main__":
    raise SystemExit(main())
