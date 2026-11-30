#!/usr/bin/env bash
# Package tracked sources plus the already-built revision-pinned tools.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
destination=$(realpath -m -- "${1:?fresh kit directory required}")
wheelhouse=$(realpath -- "${2:?wheelhouse required}")
if [[ -e "$destination" || -L "$destination" ]]; then
    echo "Kit destination must be fresh." >&2
    exit 2
fi
test "$(cat foundation-revision.txt)" = "$(git rev-parse HEAD)"
sha256sum --check --quiet foundation-sha256.txt
mkdir -p "$destination/r5900" "$destination/wheelhouse"
git archive HEAD common tools_r5900 tests_llvm_to_c tests_r5900 llvm_to_c CMakeLists.txt README.md |
    tar -xf - -C "$destination"
git -C r5900 archive HEAD | tar -xf - -C "$destination/r5900"
test "$(git rev-parse HEAD:r5900)" = "$(git -C r5900 rev-parse HEAD)"
printf 'parent=%s\nr5900=%s\n' "$(git rev-parse HEAD)" "$(git -C r5900 rev-parse HEAD)" > "$destination/kit-revision.txt"
for file in build-llvm-to-c/llvm_to_c/llvm_to_c build-ee-inventory/r5900/ee_recomp build-ee-inventory/r5900/ee_game_runner; do
    install -D -m 0755 "$file" "$destination/$file"
done
cp -- "$wheelhouse"/llvmlite-0.50.0-*.whl "$destination/wheelhouse/"
(cd "$destination" && find . -type f ! -path ./kit-sha256.txt -print0 |
    LC_ALL=C sort -z | xargs -0 sha256sum > kit-sha256.txt)
