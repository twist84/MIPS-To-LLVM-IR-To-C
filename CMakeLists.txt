cmake_minimum_required(VERSION 4.5.1)
project(MIPS_To_LLVM_IR_To_C LANGUAGES C CXX)

option(MIPS_BUILD_R5900 "Build the PlayStation 2 recompiler and runtime" ON)
option(MIPS_BUILD_R3000A "Build the PlayStation R3000A prototype lifter" ON)

# No target uses C++ modules.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(MIPS_BUILD_R5900 OR MIPS_BUILD_R3000A)
    add_subdirectory(common)
endif()

if(MIPS_BUILD_R3000A)
    add_subdirectory(r3000a)
endif()

if(MIPS_BUILD_R5900)
    include(r5900/targets.cmake)
endif()
