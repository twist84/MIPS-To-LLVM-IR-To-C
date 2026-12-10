cmake_minimum_required(VERSION 4.5.1)
project(MIPS_To_LLVM_IR_To_C LANGUAGES C CXX)

option(MIPS_BUILD_R5900 "Build the PlayStation 2 recompiler and runtime" ON)
option(MIPS_BUILD_R3000A "Build the PlayStation R3000A prototype lifter" ON)
option(MIPS_BUILD_RAYLIB_LAUNCHER "Build the experimental native PS2 launcher (Windows)" OFF)
option(MIPS_BUILD_EE_ORC "Build optional native EE LLVM ORC bridge" OFF)
option(MIPS_BUILD_LLVM_TO_C "Build the experimental LLVM IR-to-C backend" OFF)
option(MIPS_BUILD_PS2_BACKEND "Build the native C++23 PS2 tooling backend" OFF)
option(MIPS_BUILD_PS2_BACKEND_LLVM "Build optional native LLVM 22 object emitter" OFF)
option(MIPS_BUILD_PS2_BACKEND_ARCHIVE "Build optional native recovery archive maintenance CLI (libarchive)" OFF)
option(MIPS_BUILD_EE_REFERENCE_TESTS "Build independent EmotionEngine-Reference consumer tests" OFF)

if(MIPS_BUILD_PS2_BACKEND_ARCHIVE AND NOT MIPS_BUILD_PS2_BACKEND)
    message(FATAL_ERROR "Archive maintenance requires MIPS_BUILD_PS2_BACKEND=ON")
endif()

if(MIPS_BUILD_RAYLIB_LAUNCHER AND (NOT MIPS_BUILD_PS2_BACKEND OR NOT MIPS_BUILD_PS2_BACKEND_LLVM))
    message(FATAL_ERROR "Native launcher requires MIPS_BUILD_PS2_BACKEND=ON and MIPS_BUILD_PS2_BACKEND_LLVM=ON; use scripts_r5900/build_ps2_cpp23.bat")
endif()

# LLVMConfig.cmake selects the SDK's Windows CRT in its directory scope.
# The integrated launcher links ps2_backend and raylib directly, so discover
# LLVM before creating ANY host targets in the unified configuration. This
# makes their inherited CRT agree with the SDK, including C dependencies.
# Ordinary standalone and legacy builds retain their existing CRT selection.
if(WIN32 AND MIPS_BUILD_RAYLIB_LAUNCHER AND MIPS_BUILD_PS2_BACKEND AND MIPS_BUILD_PS2_BACKEND_LLVM)
    find_package(LLVM REQUIRED CONFIG)
    if(NOT LLVM_VERSION_MAJOR EQUAL 22)
        message(FATAL_ERROR "Unified native launcher requires LLVM 22.x")
    endif()
endif()

set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
enable_testing()

if(MIPS_BUILD_R5900 OR MIPS_BUILD_R3000A OR MIPS_BUILD_LLVM_TO_C)
    add_subdirectory(common)
endif()

foreach(cpu IN ITEMS R5900 R3000A)
    if(MIPS_BUILD_${cpu})
        string(TOLOWER "${cpu}" project_dir)
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${project_dir}/CMakeLists.txt")
            message(FATAL_ERROR "${project_dir} is missing. Run git submodule update --init --recursive.")
        endif()
        if(cpu STREQUAL "R5900")
            set(R5900_TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900")
            set(R5900_TOOLS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools_r5900")
            set(R5900_WORKSPACE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
        add_subdirectory("${project_dir}")
    endif()
endforeach()

# The expanded AOT differential holds multiple full microprogram/data/state
# snapshots and replay records. Match the runner's existing Windows stack
# reserve for this test executable, including clang++/lld-link builds.
if(WIN32 AND TARGET ee_vu1_aot_fixture)
    target_link_options(ee_vu1_aot_fixture PRIVATE "LINKER:/STACK:8388608")
endif()

# Parent-only gameplay diagnostic accounting regression.
if(MIPS_BUILD_R5900)
    add_executable(ee_performance_sample_test tests_r5900/smoke/ee_performance_sample_test.cpp)
    target_include_directories(ee_performance_sample_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/r5900/src/runtime")
    target_compile_features(ee_performance_sample_test PRIVATE cxx_std_17)
    add_test(NAME ee_performance_sample COMMAND ee_performance_sample_test)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME windows_llvm_sdk_extraction
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_windows_llvm_sdk_extraction.py")
        add_test(NAME ee_patch_jit_preflight
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_ee_patch_jit.py")
        add_test(NAME ee_jit_discovery_journal
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_ee_jit_discovery.py")
        add_test(NAME gameplay_profile_accounting
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_packed_profile_compare.py")
        add_test(NAME ee_hot_layout_accounting
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_ee_hot_layout.py")
        add_test(NAME ee_boundary_attribution_accounting
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_ee_boundary_attribution.py")
        add_test(NAME ee_host_core_accounting
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_ee_host_core_evidence.py")
        add_test(NAME ee_fastmem_accounting
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_ee_fastmem_evidence.py")
        add_test(NAME ee_full_guest_pgo_accounting
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_ee_full_guest_pgo.py")
        add_test(NAME vif1_join_attribution_accounting
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests_r5900/tools/test_vif1_join_attribution.py")
    endif()
endif()

if(MIPS_BUILD_LLVM_TO_C)
    add_subdirectory(llvm_to_c)
endif()

if(MIPS_BUILD_EE_ORC)
    add_subdirectory(ee_orc)
endif()

if(MIPS_BUILD_PS2_BACKEND)
    add_subdirectory(ps2_backend)
endif()

if(MIPS_BUILD_RAYLIB_LAUNCHER)
    if(NOT WIN32 OR NOT MIPS_BUILD_R5900 OR NOT TARGET raylib)
        message(FATAL_ERROR "Native launcher requires Windows, MIPS_BUILD_R5900=ON, EE_ENABLE_WEBGPU=ON and EE_ENABLE_RAYLIB_WINDOW=ON")
    endif()
    add_subdirectory(launcher)
endif()

if(MIPS_BUILD_EE_REFERENCE_TESTS)
    add_subdirectory(tests_reference)
endif()
