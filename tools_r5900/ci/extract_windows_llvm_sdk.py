"""Extract a verified LLVM SDK archive with Python's built-in XZ decoder."""
import os
from pathlib import Path
import sys
import tarfile
import tempfile

REQUIRED = (
    "bin/clang.exe",
    "bin/lld-link.exe",
    "include/llvm/IR/Module.h",
    "include/llvm/ExecutionEngine/Orc/LLJIT.h",
    "lib/cmake/llvm/LLVMConfig.cmake",
    "lib/LLVMCore.lib",
    "lib/LLVMIRReader.lib",
    "lib/LLVMSupport.lib",
    "lib/LLVMOrcJIT.lib",
)


def check_destination(root):
    if root.is_symlink() or (hasattr(root, "is_junction") and root.is_junction()):
        raise ValueError("SDK destination is a link")
    if root.exists() and (not root.is_dir() or any(root.iterdir())):
        raise ValueError("SDK destination must be absent or empty")


def extract(archive, root, receipt):
    root = Path(os.path.abspath(root))
    check_destination(root)
    root.parent.mkdir(parents=True, exist_ok=True)
    # Keep incomplete extraction separate from the destination. The temporary
    # directory is on the same volume so publishing requires no second copy.
    with tempfile.TemporaryDirectory(prefix=".llvm-sdk-", dir=root.parent) as temporary:
        staging = Path(temporary)
        with tarfile.open(archive, mode="r:xz") as source:
            source.extractall(staging, filter="data")
        children = list(staging.iterdir())
        if len(children) != 1 or not children[0].is_dir() or children[0].is_symlink():
            raise ValueError("expected a single SDK archive root directory")
        sdk = children[0]
        for name in REQUIRED:
            if not (sdk / name).is_file():
                raise ValueError(f"incomplete LLVM development SDK: {name}")
        (sdk / "foundation-sdk-receipt.txt").write_text(receipt + "\n", encoding="ascii")
        check_destination(root)
        if root.exists():
            root.rmdir()  # Never recursively remove a user-owned destination.
        sdk.rename(root)


if __name__ == "__main__":
    if len(sys.argv) != 4:
        raise SystemExit("usage: extract_windows_llvm_sdk.py archive.tar.xz root verified_sha256")
    extract(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
