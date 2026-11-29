"""Resolve the parent-owned tooling separately from the R5900 source tree."""

from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
WORKSPACE_DIR = TOOLS_DIR.parent
SOURCE_DIR = WORKSPACE_DIR / "r5900"
GENERATED_DIR = WORKSPACE_DIR / "generated"
EE_DIR = GENERATED_DIR / "ee"
VU1_DIR = GENERATED_DIR / "vu1"
IOP_DIR = GENERATED_DIR / "iop"
RUNTIME_DIR = WORKSPACE_DIR / "runtime"


def is_default_ee(work):
    return Path(work).resolve() == EE_DIR.resolve()


def history_dir(work):
    return (RUNTIME_DIR / "recovery" / "ee-known-manifests"
            if is_default_ee(work) else Path(work).parent / "ee-known-manifests")


def tools_dir(source_root):
    """Keep synthetic source roots usable without fingerprinting unrelated files."""
    source_root = Path(source_root)
    if source_root.resolve() == SOURCE_DIR.resolve():
        return TOOLS_DIR
    return source_root / "tools"
