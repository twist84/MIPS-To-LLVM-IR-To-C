#!/usr/bin/env bash
# Run the revision-pinned, prebuilt Linux validation kit without an LLVM dev SDK.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/../.." && pwd)
if [[ ! -f "$root/kit-sha256.txt" ]]; then
    echo "This launcher requires an extracted CI retail validation kit." >&2
    exit 2
fi
if [[ $(uname -s) != Linux || $(uname -m) != x86_64 ]]; then
    echo "The prebuilt kit targets Linux x86_64 (Ubuntu 24.04 or compatible WSL)." >&2
    exit 2
fi
(cd "$root" && sha256sum --check --quiet kit-sha256.txt)
for tool in python3 clang-22 c++ nm readelf; do
    command -v "$tool" >/dev/null || { echo "Missing runtime tool: $tool" >&2; exit 2; }
done
test -x /usr/bin/time
converter="$root/build-llvm-to-c/llvm_to_c/llvm_to_c"
build="$root/build-ee-inventory/r5900"
for exe in "$converter" "$build/ee_recomp" "$build/ee_game_runner"; do
    test -x "$exe"
    dependencies=$(ldd "$exe")
    if grep -q 'not found' <<< "$dependencies"; then
        printf '%s\n' "$dependencies" >&2
        exit 2
    fi
done
clang-22 --version
cat "$root/kit-revision.txt"
venv=$(mktemp -d)
trap 'rm -rf "$venv"' EXIT
python3 -m venv "$venv"
"$venv/bin/python" -m pip install --no-index --find-links "$root/wheelhouse" llvmlite==0.50.0
export PYTHONDONTWRITEBYTECODE=1
if [[ "$#" == 1 && "$1" == --self-test ]]; then
    "$venv/bin/python" "$root/tests_llvm_to_c/test_fixed_replay.py" \
        "$build" "$converter" "$(command -v clang-22)"
else
    # Append the fixed tools last so the caller cannot accidentally select a
    # different converter or runner. The kit itself is headless.
    for argument in "$@"; do
        if [[ "$argument" == --webgpu ]]; then
            echo "The prebuilt kit uses a headless runner; WebGPU needs a separate build." >&2
            exit 2
        fi
    done
    "$venv/bin/python" "$root/tools_r5900/compare_ee_c23_replay.py" "$@" \
        --runner "$build/ee_game_runner" --ee-recomp "$build/ee_recomp" \
        --llvm-to-c "$converter" --clang "$(command -v clang-22)"
fi
