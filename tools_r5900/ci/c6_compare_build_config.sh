#!/usr/bin/env bash
# Compare effective CMake cache inputs for the two C6 builds.
set -euo pipefail

if [[ "$#" != 2 || ! -f "$1" || ! -f "$2" ]]; then
    echo "Usage: $0 CANDIDATE_CACHE BASELINE_CACHE" >&2
    exit 2
fi

# A cache entry with an empty value is distinct from a missing entry.
# Ignore the CMake cache type, which may differ for command-line values.
cache_entry()
{
    awk -v key="$2" '
        index($0, key ":") == 1 && index($0, "=") != 0 {
            count++
            print substr($0, index($0, "=") + 1)
        }
        END { if (count != 1) exit 1 }
    ' "$1"
}

compare()
{
    local key="$1" required="$2" candidate baseline
    local candidate_count baseline_count
    candidate_count="$(awk -v key="$key" 'index($0,key ":")==1 {n++} END {print n+0}' "$candidate_cache")"
    baseline_count="$(awk -v key="$key" 'index($0,key ":")==1 {n++} END {print n+0}' "$baseline_cache")"
    if [[ "$required" == optional && "$candidate_count" == 0 && "$baseline_count" == 0 ]]; then
        return 0
    fi
    if [[ "$candidate_count" != 1 || "$baseline_count" != 1 ]] ||
        ! candidate="$(cache_entry "$candidate_cache" "$key")" ||
        ! baseline="$(cache_entry "$baseline_cache" "$key")" ||
        [[ "$candidate" != "$baseline" ]]; then
        echo "C6 compiler configuration differs: $key" >&2
        return 1
    fi
    printf 'C6 matched config %s=%s\n' "$key" "$candidate"
}

candidate_cache="$1"
baseline_cache="$2"
for key in CMAKE_C_COMPILER CMAKE_CXX_COMPILER CMAKE_BUILD_TYPE CMAKE_GENERATOR \
    CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_C_FLAGS_RELEASE CMAKE_CXX_FLAGS_RELEASE \
    CMAKE_EXE_LINKER_FLAGS CMAKE_SHARED_LINKER_FLAGS CMAKE_MODULE_LINKER_FLAGS \
    CMAKE_EXE_LINKER_FLAGS_RELEASE CMAKE_SHARED_LINKER_FLAGS_RELEASE CMAKE_MODULE_LINKER_FLAGS_RELEASE \
    BUILD_TESTING EE_ENABLE_WEBGPU EE_ENABLE_RAYLIB_WINDOW EE_ENABLE_PROFILING_SYMBOLS \
    EE_HOST_RUNTIME_IPO EE_MSVC_WARNINGS_AS_ERRORS EE_CLANG_WARNINGS_AS_ERRORS; do
    compare "$key" required
done
for key in CMAKE_INTERPROCEDURAL_OPTIMIZATION CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE \
    CMAKE_C_COMPILER_LAUNCHER CMAKE_CXX_COMPILER_LAUNCHER CMAKE_TOOLCHAIN_FILE \
    CMAKE_SYSROOT CMAKE_C_COMPILER_TARGET CMAKE_CXX_COMPILER_TARGET; do
    compare "$key" optional
done
