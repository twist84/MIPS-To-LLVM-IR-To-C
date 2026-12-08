#!/usr/bin/env bash
# One-time C6 acceptance: independently build the original pinned source
# with the same parent fixture sources, shared code and host compiler.
set -euo pipefail

if [[ "$#" != 2 ]]; then
    echo "Usage: $0 ROOT BUILD_DIR|--preflight" >&2
    exit 2
fi
root="$(cd "$1" && pwd)"
source="$root/r5900"
parent_revision="$(git -C "$root" rev-parse HEAD)"
baseline=f1766b9ce3851f1471fb4dfb36668c4c5d3600aa
candidate="$(git -C "$source" rev-parse HEAD)"
pin="$(git -C "$root" ls-tree HEAD r5900 | awk '{print $3}')"
if [[ "$candidate" != "$pin" || "$candidate" == "$baseline" ]]; then
    echo "C6 requires a checked-out integrated candidate gitlink, not the original pin" >&2
    exit 1
fi
# The parent owns shared code, fixtures and the comparison scripts.
# Ignore only worktree dirt inside submodules, not changed gitlinks.
check_parent()
{
    if [[ "$(git -C "$root" rev-parse HEAD)" != "$parent_revision" ]] ||
        ! git -C "$root" diff --quiet --ignore-submodules=dirty HEAD --; then
        echo "C6 parent revision or tracked inputs changed" >&2
        exit 1
    fi
}
check_parent
# The standalone-qualified C6.11 tree is the acceptance candidate.
# A squash commit is permitted only if its tree is identical.
expected_tree=55c3c9c89165b61f2de6cc7c05dd639abfe50b22
actual_tree="$(git -C "$source" rev-parse 'HEAD^{tree}')"
if [[ "$actual_tree" != "$expected_tree" ]]; then
    echo "C6 candidate tree differs from standalone-qualified C6.11" >&2
    exit 1
fi
if [[ -n "$(git -C "$source" status --porcelain --untracked-files=no)" ]]; then
    echo "C6 candidate source has tracked modifications" >&2
    exit 1
fi
for file in src/llvm/module_builder_cfg.cpp src/runtime/ee_vu1_helper_ir.h src/runtime/ee_vu0_micro_decode.h src/tools/ee_runner_gs_capture.cpp; do
    test -f "$source/$file"
done
# The same exact revision/source checks run before configuration and
# again before cross-revision comparisons. No build is needed here.
if [[ "$2" == "--preflight" ]]; then
    echo "C6 source preflight: PASS candidate=$candidate tree=$actual_tree"
    exit 0
fi
build="$(cd "$2" && pwd)"
cache="$build/CMakeCache.txt"
cc="$(sed -n 's/^CMAKE_C_COMPILER:[^=]*=//p' "$cache")"
cxx="$(sed -n 's/^CMAKE_CXX_COMPILER:[^=]*=//p' "$cache")"
test -n "$cc"
test -n "$cxx"
grep -qx 'CMAKE_BUILD_TYPE:STRING=Release' "$cache"
grep -qx 'CMAKE_GENERATOR:INTERNAL=Ninja' "$cache"
python="$root/.venv/bin/python"
test -x "$python"
grep -Fxq "CMAKE_HOME_DIRECTORY:INTERNAL=$source" "$cache"
require_cache_path()
{
    local key="$1" value="$2"
    if ! grep -Fxq "$key:PATH=$value" "$cache" &&
        ! grep -Fxq "$key:FILEPATH=$value" "$cache" &&
        ! grep -Fxq "$key:UNINITIALIZED=$value" "$cache"; then
        echo "C6 configured input differs: $key" >&2
        exit 1
    fi
}
require_cache_path FETCHCONTENT_SOURCE_DIR_MIPS_SHARED "$root"
require_cache_path R5900_TESTS_DIR "$root/tests_r5900"
require_cache_path R5900_TOOLS_DIR "$root/tools_r5900"
require_cache_path R5900_WORKSPACE_DIR "$root"
require_cache_path Python3_EXECUTABLE "$python"
# Fail if mandatory fixtures silently disappeared from the configured build.
ctest --test-dir "$build" --show-only=json-v1 | "$python" "$root/tools_r5900/ci/c6_ctest_evidence.py"
echo "C6 baseline=$baseline candidate=$candidate parent=$parent_revision"
echo "C6 candidate tree=$actual_tree"
echo "C6 original tree will be resolved from the exact baseline commit"
echo "C compiler=$cc C++ compiler=$cxx"
"$cc" --version
"$cxx" --version

scratch="$(mktemp -d)"
base_source="$scratch/source"
base_build="$scratch/build"
legacy_source="$scratch/legacy-candidate"
cleanup()
{
    if [[ -d "$legacy_source" ]]; then
        git -C "$source" worktree remove --force "$legacy_source"
    fi
    if [[ -d "$base_source" ]]; then
        git -C "$source" worktree remove --force "$base_source"
    fi
    rm -rf "$scratch"
}
trap cleanup EXIT
if ! git -C "$source" cat-file -e "$baseline^{commit}" 2>/dev/null; then
    git -C "$source" fetch --no-tags origin "$baseline"
fi
git -C "$source" worktree add --detach "$base_source" "$baseline"
test "$(git -C "$base_source" rev-parse HEAD)" = "$baseline"
echo "C6 baseline tree=$(git -C "$base_source" rev-parse 'HEAD^{tree}')"

cmake -S "$base_source" -B "$base_build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
    "-DCMAKE_C_COMPILER=$cc" "-DCMAKE_CXX_COMPILER=$cxx" \
    "-DFETCHCONTENT_SOURCE_DIR_MIPS_SHARED=$root" \
    "-DR5900_TESTS_DIR=$root/tests_r5900" \
    "-DR5900_TOOLS_DIR=$root/tools_r5900" \
    "-DR5900_WORKSPACE_DIR=$root" "-DPython3_EXECUTABLE=$python"
# Match the effective host configuration; do not compare modules
# from builds configured with different optimization or feature flags.
cache_value()
{
    sed -n "s/^$2:[^=]*=//p" "$1"
}
for key in CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_C_FLAGS_RELEASE CMAKE_CXX_FLAGS_RELEASE EE_ENABLE_WEBGPU EE_ENABLE_RAYLIB_WINDOW EE_ENABLE_PROFILING_SYMBOLS; do
    if [[ "$(cache_value "$cache" "$key")" != "$(cache_value "$base_build/CMakeCache.txt" "$key")" ]]; then
        echo "C6 compiler configuration differs: $key" >&2
        exit 1
    fi
done
cmake --build "$base_build" --parallel 2 --target \
    ee_mmi_ir_fixture ee_vu0_transfer_ir_fixture \
    ee_scalar_specialize_ir_fixture ee_control_flow_ir_fixture ee_vu1_ir_fixture \
    ee_vu0_runtime_test

smoke="$root/tests_r5900/smoke"
unset PS2_TEST_EE_EXECUTION_PILOTS PS2_TEST_VU1_REGISTER_PILOTS
"$python" "$smoke/test_trace_helper_optimizer.py" \
    "$build/ee_mmi_ir_fixture" "$base_build/ee_mmi_ir_fixture"
"$python" "$smoke/test_ee_alignment_ir_runtime.py" \
    "$build/ee_vu0_transfer_ir_fixture" "$build/libee_cop0_jit_helpers.so" \
    "$base_build/ee_vu0_transfer_ir_fixture"
for mask in 0 4; do
    PS2_TEST_EE_EXECUTION_PILOTS="$mask" "$python" "$smoke/test_scalar_specialize_ir_runtime.py" \
        "$build/ee_scalar_specialize_ir_fixture" "$base_build/ee_scalar_specialize_ir_fixture"
done
"$python" "$smoke/test_control_flow_ir_runtime.py" \
    "$build/ee_control_flow_ir_fixture" "$base_build/ee_control_flow_ir_fixture"
for mask in 0 124 256; do
    PS2_TEST_VU1_REGISTER_PILOTS="$mask" "$python" "$smoke/test_vu1_integer_ir_runtime.py" \
        "$build/ee_vu1_ir_fixture" "$base_build/ee_vu1_ir_fixture"
done
echo "C6 cross-revision IR equivalence: PASS baseline=$baseline candidate=$candidate"

# Compare every decoded opcode classification in the existing field sweep.
"$base_build/ee_vu0_runtime_test" --decode-sweep > "$scratch/baseline-vu0.txt"
"$build/ee_vu0_runtime_test" --decode-sweep > "$scratch/candidate-vu0.txt"
test "$(wc -l < "$scratch/baseline-vu0.txt")" -eq 262144
test "$(wc -l < "$scratch/candidate-vu0.txt")" -eq 262144
cmp "$scratch/baseline-vu0.txt" "$scratch/candidate-vu0.txt"
echo "C6 VU0 decoder sweep SHA256:"
(
    cd "$scratch"
    sha256sum baseline-vu0.txt candidate-vu0.txt
)
echo "C6 VU0 decoder classification equivalence: PASS (262144 pairs)"

# The legacy direct compiler helper has its own source manifest. Build
# and execute it independently so missing extracted TUs cannot be
# masked by the CMake library, and never overwrite the CTest build.
git -C "$source" worktree add --detach "$legacy_source" "$candidate"
test "$(git -C "$legacy_source" rev-parse 'HEAD^{tree}')" = "$expected_tree"
g++ --version
CXX=g++ sh "$legacy_source/scripts/build.sh"
(
    cd "$legacy_source"
    test -x build/ee_recomp
    test -x build/ee_smoke_test
    test -x build/ee_decoder_test
    ./build/ee_smoke_test
    ./build/ee_decoder_test
)
echo "C6 legacy direct compiler build and smoke/decoder tests: PASS"
test "$(git -C "$source" rev-parse HEAD)" = "$candidate"
test -z "$(git -C "$source" status --porcelain --untracked-files=no)"
check_parent
echo "C6 acceptance build checks: PASS baseline=$baseline candidate=$candidate"
