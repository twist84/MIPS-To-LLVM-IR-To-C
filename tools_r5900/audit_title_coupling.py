#!/usr/bin/env python3
"""Inventory historical game-specific references and reject old runtime settings."""
import argparse
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
TITLE = "SDBZ"
OLD_SETTING = re.compile(r"\b" + TITLE + r"_[A-Z0-9_]+\b")
SOURCE_SUFFIXES = {".py", ".bat", ".cmd", ".sh", ".c", ".cc", ".cpp", ".h",
                   ".hpp", ".inl", ".cmake", ".yml", ".yaml", ".wgsl"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="Fail if executable source/tooling still uses the old settings, including the parent README")
    args = parser.parse_args()
    result = subprocess.run(
        ["git", "grep", "--recurse-submodules", "-I", "-n", "-i", "-E",
         TITLE + "|super dragon ball z|slus_214[.]42"],
        cwd=ROOT, text=True, encoding="utf-8", errors="replace",
        stdout=subprocess.PIPE)
    if result.returncode not in (0, 1):
        return result.returncode
    obsolete = []
    count = 0
    for line in result.stdout.splitlines():
        path, _, body = line.partition(":")
        source = Path(path)
        active_reference = (source.suffix.lower() in SOURCE_SUFFIXES or
                            source.name == "CMakeLists.txt" or path == "README.md")
        if active_reference and OLD_SETTING.search(body):
            obsolete.append(line)
        count += 1
        if not args.check:
            print(line)
    if obsolete:
        print("Obsolete runtime setting names:", file=sys.stderr)
        for line in obsolete:
            print(line, file=sys.stderr)
    print(f"Game-reference inventory: {count} matching lines; {len(obsolete)} obsolete setting lines.")
    return int(args.check and bool(obsolete))


if __name__ == "__main__":
    sys.exit(main())
