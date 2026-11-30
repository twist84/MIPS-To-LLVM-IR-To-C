#!/usr/bin/env bash
# Snapshot package payloads on the hosted Ubuntu image, not the dpkg database.
set -euo pipefail
export LC_ALL=C

packages=(llvm-22-dev clang-22 lld-22 ninja-build ccache)

installed()
{
    dpkg-query -W -f='${binary:Package}\t${Version}\t${db:Status-Status}\n' |
        awk -F '\t' '$3 == "installed" { print $1 "\t" $2 }' |
        LC_ALL=C sort
}

case "${1:-}" in
    install)
        archive="${2:?archive path required}"
        temp=$(mktemp -d)
        trap 'rm -rf "$temp"' EXIT
        installed > "$temp/before"
        sudo install -d -m 0755 /etc/apt/keyrings
        curl --fail --silent --show-error --location https://apt.llvm.org/llvm-snapshot.gpg.key |
            sudo tee /etc/apt/keyrings/llvm-archive.asc >/dev/null
        echo 'deb [signed-by=/etc/apt/keyrings/llvm-archive.asc] https://apt.llvm.org/noble/ llvm-toolchain-noble-22 main' |
            sudo tee /etc/apt/sources.list.d/llvm-22.list
        sudo apt-get update
        sudo apt-get install -y "${packages[@]}"
        installed > "$temp/after"
        # Refuse to snapshot updates/removals of base-image packages.
        # Such a snapshot could overwrite the OS on another runner.
        if [[ -n $(comm -23 "$temp/before" "$temp/after") ]]; then
            echo "SDK installed, but base-image packages changed; skipping cache snapshot" >&2
            exit 0
        fi
        comm -13 "$temp/before" "$temp/after" | cut -f1 > "$temp/packages"
        if [[ ! -s "$temp/packages" ]]; then
            echo "SDK packages already installed in base image; no snapshot needed"
            exit 0
        fi
        python3 - "$temp/packages" "$temp/files" <<'PY'
import os
from pathlib import Path
import subprocess
import sys

packages = Path(sys.argv[1]).read_text().splitlines()
files = set()
for package in packages:
    for path in subprocess.check_output(["dpkg-query", "-L", package], text=True).splitlines():
        # A package lists directories as well as files. Do not recurse
        # into shared system directories, or archive their metadata.
        if not os.path.islink(path) and os.path.isdir(path):
            continue
        if not os.path.lexists(path):
            continue
        if not path.startswith(("/usr/", "/etc/", "/lib/", "/bin/", "/sbin/")):
            raise SystemExit(f"unexpected package payload path: {path}")
        if not (os.path.isfile(path) or os.path.islink(path)):
            raise SystemExit(f"unexpected package payload type: {path}")
        files.add(path.lstrip("/"))
if not files:
    raise SystemExit("SDK payload is empty")
Path(sys.argv[2]).write_bytes(b"".join(os.fsencode(path) + b"\0" for path in sorted(files)))
PY
        sudo tar --zstd --create --file "$archive" --directory / \
            --no-recursion --null --files-from "$temp/files"
        sudo chown "$(id -u):$(id -g)" "$archive"
        du -h "$archive"
        ;;
    restore)
        archive="${2:?archive path required}"
        # Use original paths: LLVM's CMake exports and Clang's resource
        # directory can refer to the distribution's installation layout.
        # The runner is ephemeral; no APT/dpkg database is restored.
        sudo tar --zstd --extract --file "$archive" --directory / \
            --no-same-owner
        sudo ldconfig
        ;;
    verify)
        llvm-config-22 --version
        clang-22 --version
        ld.lld-22 --version
        ninja --version
        ccache --version
        test "$(llvm-config-22 --version | cut -d. -f1)" = 22
        test -f "$(llvm-config-22 --cmakedir)/LLVMConfig.cmake"
        temp=$(mktemp -d)
        trap 'rm -rf "$temp"' EXIT
        printf '#include <stdint.h>\nint main(void) { bool ok = UINT32_C(1) == 1; return !ok; }\n' > "$temp/probe.c"
        clang-22 -std=c23 -fuse-ld="$(command -v ld.lld-22)" "$temp/probe.c" -o "$temp/probe"
        "$temp/probe"
        ;;
    *)
        echo "usage: $0 install|restore|verify [archive]" >&2
        exit 2
        ;;
esac
