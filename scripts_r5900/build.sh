#!/bin/sh
# Configure the parent-owned R5900 workspace without depending on the caller's cwd.
set -eu
cd "$(dirname "$0")/.."
cmake -S r5900 -B build -DCMAKE_BUILD_TYPE=Release \
    "-DFETCHCONTENT_SOURCE_DIR_MIPS_SHARED=$PWD" \
    "-DR5900_TESTS_DIR=$PWD/tests_r5900" \
    "-DR5900_TOOLS_DIR=$PWD/tools_r5900" \
    "-DR5900_WORKSPACE_DIR=$PWD"
cmake --build build --config Release --parallel
