#!/usr/bin/env bash
# Exercise the actual gate with real Git metadata. No compilation or
# synthetic success result is permitted in this negative-path test.
set -euo pipefail

root="$(cd "$1" && pwd)"
gate="$root/tools_r5900/ci/verify_c6_ir_equivalence.sh"
bash -n "$gate"

scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
parent="$scratch/parent"
source="$parent/r5900"
build="$scratch/build"
mkdir -p "$source" "$build"
git init -q "$parent"
git init -q "$source"
commit()
{
    git -C "$1" -c user.name="C6 guard fixture" \
        -c user.email="c6-guard@example.invalid" -c commit.gpgsign=false \
        commit -qm "$2"
}
printf 'first\n' > "$source/input.txt"
git -C "$source" add input.txt
commit "$source" first
first="$(git -C "$source" rev-parse HEAD)"
git -C "$parent" update-index --add --cacheinfo "160000,$first,r5900"
printf 'parent fixture\n' > "$parent/fixture.txt"
git -C "$parent" add fixture.txt
commit "$parent" pin
printf 'second\n' > "$source/input.txt"
git -C "$source" add input.txt
commit "$source" second
second="$(git -C "$source" rev-parse HEAD)"

reject()
{
    local target="$1" diagnostic="$2" mode="$3" status=0
    local output="$scratch/output.txt"
    bash "$gate" "$target" "$mode" > "$output" 2>&1 || status=$?
    if [[ "$status" != 1 ]] || ! grep -Fxq "$diagnostic" "$output" ||
        grep -Eq 'C6 (source preflight|cross-revision IR equivalence|VU0 decoder classification equivalence|legacy direct compiler build and smoke/decoder tests|acceptance build checks): PASS' "$output"; then
        cat "$output" >&2
        echo "C6 guard did not reject as expected: $diagnostic (exit $status)" >&2
        return 1
    fi
}

for mode in --preflight "$build"; do
    reject "$parent" "C6 requires a checked-out integrated candidate gitlink, not the original pin" "$mode"
done
git -C "$parent" update-index --cacheinfo "160000,$second,r5900"
commit "$parent" "update pin"
# Test both unstaged and staged changes to parent-owned inputs.
printf 'changed fixture\n' > "$parent/fixture.txt"
for mode in --preflight "$build"; do
    reject "$parent" "C6 parent revision or tracked inputs changed" "$mode"
done
git -C "$parent" add fixture.txt
for mode in --preflight "$build"; do
    reject "$parent" "C6 parent revision or tracked inputs changed" "$mode"
done
git -C "$parent" restore --source=HEAD --staged --worktree fixture.txt
for mode in --preflight "$build"; do
    reject "$parent" "C6 candidate tree differs from standalone-qualified C6.11" "$mode"
done

# When the original gitlink is still in use, test its exact refusal too.
original=f1766b9ce3851f1471fb4dfb36668c4c5d3600aa
if [[ "$(git -C "$root" ls-tree HEAD r5900 | awk '{print $3}')" == "$original" ]]; then
    test "$(git -C "$root/r5900" rev-parse HEAD)" = "$original"
    for mode in --preflight "$build"; do
        reject "$root" "C6 requires a checked-out integrated candidate gitlink, not the original pin" "$mode"
    done
fi
# Exercise the real cache comparator independently of the qualified tree.
compare="$root/tools_r5900/ci/c6_compare_build_config.sh"
bash -n "$compare"
candidate_cache="$scratch/candidate.cache"
baseline_cache="$scratch/baseline.cache"
for key in CMAKE_C_COMPILER CMAKE_CXX_COMPILER CMAKE_BUILD_TYPE CMAKE_GENERATOR \
    CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_C_FLAGS_RELEASE CMAKE_CXX_FLAGS_RELEASE \
    CMAKE_EXE_LINKER_FLAGS CMAKE_SHARED_LINKER_FLAGS CMAKE_MODULE_LINKER_FLAGS \
    CMAKE_EXE_LINKER_FLAGS_RELEASE CMAKE_SHARED_LINKER_FLAGS_RELEASE CMAKE_MODULE_LINKER_FLAGS_RELEASE \
    BUILD_TESTING EE_ENABLE_WEBGPU EE_ENABLE_RAYLIB_WINDOW EE_ENABLE_PROFILING_SYMBOLS \
    EE_HOST_RUNTIME_IPO EE_MSVC_WARNINGS_AS_ERRORS EE_CLANG_WARNINGS_AS_ERRORS; do
    printf '%s:STRING=\n' "$key"
done > "$candidate_cache"
cp "$candidate_cache" "$baseline_cache"
bash "$compare" "$candidate_cache" "$baseline_cache" > "$scratch/config.log"

reject_config()
{
    local key="$1" status=0
    bash "$compare" "$candidate_cache" "$baseline_cache" > "$scratch/config.log" 2>&1 || status=$?
    test "$status" = 1
    grep -Fxq "C6 compiler configuration differs: $key" "$scratch/config.log"
}
sed -i '/^EE_HOST_RUNTIME_IPO:/d' "$baseline_cache"
reject_config EE_HOST_RUNTIME_IPO
cp "$candidate_cache" "$baseline_cache"
sed -i 's/^EE_HOST_RUNTIME_IPO:STRING=$/EE_HOST_RUNTIME_IPO:BOOL=ON/' "$baseline_cache"
reject_config EE_HOST_RUNTIME_IPO
cp "$candidate_cache" "$baseline_cache"
printf 'CMAKE_CXX_COMPILER_LAUNCHER:STRING=ccache\n' >> "$baseline_cache"
reject_config CMAKE_CXX_COMPILER_LAUNCHER
cp "$candidate_cache" "$baseline_cache"
printf 'CMAKE_CXX_FLAGS:STRING=\n' >> "$baseline_cache"
reject_config CMAKE_CXX_FLAGS
cp "$candidate_cache" "$baseline_cache"
bash "$compare" "$candidate_cache" "$baseline_cache" > "$scratch/config.log"
echo "C6 acceptance refusal guards: PASS (negative paths only)"
