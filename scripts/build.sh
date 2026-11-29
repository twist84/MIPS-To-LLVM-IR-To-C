#!/bin/sh
# Portable build without CMake/clang (g++ only). Usage: ./scripts/build.sh
set -e
# Resolve the checkout root independently of the caller's working directory.
cd "$(dirname "$0")/.."
SRCS="r5900/src/ee/decoder.cpp r5900/src/ee/opcode_tables.cpp r5900/src/ee/function_analyzer.cpp r5900/src/elf/elf_loader.cpp r5900/src/llvm/llvm_context.cpp r5900/src/llvm/module_builder.cpp r5900/src/llvm/object_emitter.cpp r5900/src/lift/instruction_lifter.cpp r5900/src/lift/native_codegen.cpp r5900/src/runtime/ee_memory.cpp r5900/src/runtime/ee_exceptions.cpp"
INC="-Ir5900/include -Ir5900/include/ee -Ir5900/src/llvm -Ir5900/src/lift -Ir5900/src/runtime"
CXX=${CXX:-g++}
mkdir -p build/recompiled
$CXX -std=c++23 -O1 $INC -o build/ee_smoke_test tests/smoke/smoke_test.cpp tests/smoke/native_smoke.cpp $SRCS
$CXX -std=c++23 -O1 $INC -o build/ee_recomp r5900/src/tools/ee_recomp_main.cpp r5900/src/ee/ee_recomp.cpp $SRCS
$CXX -std=c++23 -O1 -Wall -Wextra $INC -o build/ee_decoder_test \
    tests/decoder/decoder_test.cpp r5900/src/ee/decoder.cpp \
    r5900/src/ee/function_analyzer.cpp r5900/src/ee/recompiled_functions.cpp \
    r5900/src/elf/elf_loader.cpp r5900/src/lift/instruction_lifter.cpp
