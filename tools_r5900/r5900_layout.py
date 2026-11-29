"""Resolve the parent-owned tooling separately from the R5900 source tree."""

from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
WORKSPACE_DIR = TOOLS_DIR.parent
SOURCE_DIR = WORKSPACE_DIR / "r5900"


def tools_dir(source_root):
    """Keep synthetic source roots usable without fingerprinting unrelated files."""
    source_root = Path(source_root)
    if source_root.resolve() == SOURCE_DIR.resolve():
        return TOOLS_DIR
    return source_root / "tools"
