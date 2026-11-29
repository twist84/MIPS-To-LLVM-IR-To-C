cmake_minimum_required(VERSION 3.25)

project(R3000A_LLVM_IR
    VERSION 0.1.0
    DESCRIPTION "Experimental PlayStation R3000A static recompilation"
    LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
    add_subdirectory(../common common)
endif()

add_library(r3000a_ir_lifter
    src/r3000a/ir_lifter.cpp)

target_include_directories(r3000a_ir_lifter
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(r3000a_ir_lifter PUBLIC mips_ir_lifter)

if(MSVC)
    target_compile_options(r3000a_ir_lifter PRIVATE /W4 /permissive-)
else()
    target_compile_options(r3000a_ir_lifter PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(r3000a-lift
    src/tools/r3000a_lift_main.cpp)

target_link_libraries(r3000a-lift PRIVATE r3000a_ir_lifter)
