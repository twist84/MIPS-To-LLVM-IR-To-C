# Isolated IR PGO probe. No production guest source, cache or runtime policy changes.
cmake_minimum_required(VERSION 3.21)
foreach(input CLANG PROFDATA DRIVER OUTPUT)
    if(NOT DEFINED ${input})
        message(FATAL_ERROR "Missing preflight input: ${input}")
    endif()
endforeach()
# Each CTest invocation gets a new evidence directory so a rerun cannot
# consume a previous profile or object cache.
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
set(OUTPUT "${OUTPUT}/run-${nonce}")
if(EXISTS "${OUTPUT}")
    message(FATAL_ERROR "IR PGO preflight output must be fresh")
endif()
file(MAKE_DIRECTORY "${OUTPUT}")
message(STATUS "IR PGO preflight evidence: ${OUTPUT}")
function(run)
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${OUTPUT}"
        RESULT_VARIABLE result OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "IR PGO preflight command failed: ${ARGN}\n${stdout}\n${stderr}")
    endif()
    set(command_output "${stdout}" PARENT_SCOPE)
endfunction()
foreach(tool CLANG PROFDATA)
    run("${${tool}}" --version)
    string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" ${tool}_version "${command_output}")
endforeach()
if(NOT CLANG_version MATCHES "^22\\." OR NOT CLANG_version STREQUAL PROFDATA_version)
    message(FATAL_ERROR "Expected matching LLVM 22 Clang and llvm-profdata")
endif()
file(WRITE "${OUTPUT}/probe.ll" [=[
source_filename = "ee_pgo_probe.ll"
declare i32 @ee_pgo_hot(ptr, ptr)
declare i32 @ee_pgo_cold(ptr, ptr)
define i32 @guest_pgo_probe(ptr %cpu, ptr %rt) {
entry:
  %x = load i32, ptr %cpu, align 4
  %test = icmp eq i32 %x, 0
  br i1 %test, label %hot, label %cold
hot:
  %a = call i32 @ee_pgo_hot(ptr %cpu, ptr %rt)
  ret i32 %a
cold:
  %b = call i32 @ee_pgo_cold(ptr %cpu, ptr %rt)
  ret i32 %b
}
]=])
file(WRITE "${OUTPUT}/targets.c" [=[
#include <stdint.h>
uint32_t ee_pgo_hot(void* cpu, void* rt) { (void)rt; return *(uint32_t*)cpu + 1; }
uint32_t ee_pgo_cold(void* cpu, void* rt) { (void)rt; return *(uint32_t*)cpu + 2; }
]=])
set(flags -O2 -Wno-override-module -Werror=profile-instr-out-of-date)
if(WIN32)
    set(suffix .dll)
    set(link_flags -fuse-ld=lld "-Wl,/export:guest_pgo_probe")
else()
    set(suffix .so)
    list(APPEND flags -fPIC)
endif()
run("${CLANG}" ${flags} -c targets.c -o targets.o)
run("${CLANG}" ${flags} -fprofile-generate -fprofile-update=atomic -c probe.ll -o training.o)
run("${CLANG}" -shared ${link_flags} -fprofile-generate training.o targets.o -o "training${suffix}")
# Clang's CGProfile pass emits conventional-linker call graph metadata.
# ELF lowers it to SHT_REL, which x86-64 JITLink rejects. Disable that
# pass for textual IR handed to ORC only; keep AOT flags unchanged.
set(orc_ir_flags)
if(UNIX AND NOT APPLE)
    list(APPEND orc_ir_flags -fno-integrated-as)
endif()
foreach(lifetime exit unload)
    run("${CMAKE_COMMAND}" -E env "LLVM_PROFILE_FILE=${OUTPUT}/${lifetime}.profraw"
        "${DRIVER}" "${lifetime}" "${OUTPUT}/training${suffix}")
    run("${PROFDATA}" merge -o "${lifetime}.profdata" "${lifetime}.profraw")
    run("${PROFDATA}" show --all-functions --counts "${lifetime}.profdata")
    if(NOT command_output MATCHES "Instrumentation level: IR" OR NOT command_output MATCHES "guest_pgo_probe:")
        message(FATAL_ERROR "IR instrumentation profile missing probe: ${lifetime}")
    endif()
    file(WRITE "${OUTPUT}/${lifetime}-counts.txt" "${command_output}")
    run("${CLANG}" ${flags} -Werror=profile-instr-unprofiled
        ${orc_ir_flags} "-fprofile-use=${OUTPUT}/${lifetime}.profdata" -S -emit-llvm probe.ll -o "${lifetime}-use.ll")
    file(READ "${OUTPUT}/${lifetime}-use.ll" weighted)
    if(UNIX AND NOT APPLE AND weighted MATCHES "CG Profile")
        message(FATAL_ERROR "Conventional-linker call graph metadata remains in ORC input")
    endif()
    if(NOT weighted MATCHES "!\\{!\"branch_weights\", i32 90, i32 10\\}")
        message(FATAL_ERROR "Expected exact measured 90:10 weights: ${lifetime}")
    endif()
endforeach()
run("${CLANG}" ${flags} -Werror=profile-instr-unprofiled
    "-fprofile-use=${OUTPUT}/exit.profdata" -c probe.ll -o optimized.o)
run("${CLANG}" -shared ${link_flags} optimized.o targets.o -o "optimized${suffix}")
run("${DRIVER}" unload "${OUTPUT}/optimized${suffix}")
file(MAKE_DIRECTORY "${OUTPUT}/orc-cache")
run("${DRIVER}" orc "${OUTPUT}/exit-use.ll" "${OUTPUT}/orc-cache")
# Direct JIT training uses the SDK's counter placement, not the AOT DLL.
run("${DRIVER}" orc-train "${OUTPUT}/probe.ll" "${OUTPUT}/orc-training.profdata")
run("${PROFDATA}" show --all-functions --counts "${OUTPUT}/orc-training.profdata")
if(NOT command_output MATCHES "Instrumentation level: IR" OR
   NOT command_output MATCHES "guest_pgo_probe:" OR
   NOT command_output MATCHES "guest_pgo_second:")
    message(FATAL_ERROR "ORC profile missing independent function records: ${command_output}")
endif()
string(REGEX MATCHALL "Block counts: \\[(10, 90|90, 10)\\]" direct_counts "${command_output}")
list(LENGTH direct_counts direct_count_records)
if(NOT direct_count_records EQUAL 2)
    message(FATAL_ERROR "ORC counter profile differs: ${command_output}")
endif()
file(WRITE "${OUTPUT}/orc-training-counts.txt" "${command_output}")
message(STATUS "IR PGO: native exit/unload, exact weights, optimized AOT, ORC cold/warm and direct ORC counters passed")
