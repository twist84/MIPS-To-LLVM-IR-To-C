cmake_minimum_required(VERSION 3.21)
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
set(OUTPUT "${OUTPUT}/run-${nonce}")
file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/canonical.ll" [=[
source_filename = "aot-layout.ll"
declare i32 @hot(ptr, ptr)
declare i32 @cold(ptr, ptr)
define i32 @ee_fn_00000004(ptr %cpu, ptr %rt) {
entry:
  %x = load i32, ptr %cpu, align 4
  %test = icmp eq i32 %x, 0
  br i1 %test, label %a, label %b
a:
  %h = call i32 @hot(ptr %cpu, ptr %rt)
  ret i32 %h
b:
  %c = call i32 @cold(ptr %cpu, ptr %rt)
  ret i32 %c
}
]=])
execute_process(COMMAND "${CLANG}" --version RESULT_VARIABLE result OUTPUT_VARIABLE version)
if(NOT result STREQUAL "0" OR NOT version MATCHES "clang version 22\\.")
    message(FATAL_ERROR "Expected Clang 22")
endif()
execute_process(COMMAND "${CLANG}" -O2 -Wno-override-module -fprofile-generate
    -fprofile-update=atomic -S -emit-llvm "${OUTPUT}/canonical.ll" -o "${OUTPUT}/lowered.ll"
    RESULT_VARIABLE result)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Clang AOT instrumentation fixture failed")
endif()
file(SHA256 "${OUTPUT}/canonical.ll" canonical_hash)
execute_process(COMMAND "${DRIVER}" "${OUTPUT}/lowered.ll" "${canonical_hash}" RESULT_VARIABLE result)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Clang AOT descriptor inspection failed")
endif()

execute_process(COMMAND "${DRIVER}" "${CLANG}" "${OUTPUT}/canonical.ll" "${OUTPUT}/training-object"
    RESULT_VARIABLE result)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Clang AOT training object provenance fixture failed")
endif()
