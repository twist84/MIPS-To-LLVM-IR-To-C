#!/usr/bin/env python3
"""Inspect CRC-matched PNACH groups without applying any game modifications."""
import argparse
from dataclasses import asdict
import json
from pathlib import Path
import sys

from r5900_layout import RUNTIME_DIR, WORKSPACE_DIR, game_identity

sys.path.insert(0, str(WORKSPACE_DIR))
from common.ps2_patches import discover_pnach, parse_pnach, select_groups


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--patch-dir", type=Path, default=RUNTIME_DIR / "patches")
    parser.add_argument("--group", action="append", default=[], help="Exact group name; repeat to select")
    args = parser.parse_args()
    try:
        _, identity = game_identity(args.elf)
        path = discover_pnach(args.patch_dir, identity["crc"])
        result = {"schema": "ps2-patch-inspection-v1", "elf": identity,
                  "patch": None, "groups": [], "selected_groups": args.group,
                  "writes": [], "applied": False}
        if path is not None:
            patch = parse_pnach(path.read_bytes())
            result["patch"] = {"path": str(path), "sha256": patch.sha256,
                               "gametitle": patch.gametitle}
            result["groups"] = [{"name": group.name, "metadata": group.metadata,
                                 "write_count": len(group.writes)} for group in patch.groups]
            result["writes"] = [asdict(write) for write in select_groups(patch, args.group)]
        elif args.group:
            raise ValueError("selected groups but no CRC-matched patch file")
        print(json.dumps(result, indent=2))
    except (OSError, ValueError) as error:
        parser.exit(1, f"Patch inspection refused: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
