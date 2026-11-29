cmake_minimum_required(VERSION 4.5.1)
project(MIPS_To_LLVM_IR_To_C LANGUAGES C CXX)

option(MIPS_BUILD_R5900 "Build the PlayStation 2 recompiler and runtime" ON)
option(MIPS_BUILD_R3000A "Build the PlayStation R3000A prototype lifter" ON)

set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
enable_testing()

if(MIPS_BUILD_R5900 OR MIPS_BUILD_R3000A)
    add_subdirectory(common)
endif()

foreach(cpu IN ITEMS R5900 R3000A)
    if(MIPS_BUILD_${cpu})
        string(TOLOWER "${cpu}" project_dir)
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${project_dir}/CMakeLists.txt")
            message(FATAL_ERROR "${project_dir} is missing. Run git submodule update --init --recursive.")
        endif()
        add_subdirectory("${project_dir}")
    endif()
endforeach()
