# Optional converter: ordinary PS2/PS1 builds do not require an LLVM SDK.
find_package(LLVM REQUIRED CONFIG)
if(NOT LLVM_VERSION_MAJOR EQUAL 22)
    message(FATAL_ERROR "llvm_to_c requires LLVM 22.x (found ${LLVM_PACKAGE_VERSION})")
endif()
llvm_map_components_to_libnames(llvm_to_c_llvm_libs core irreader support)
separate_arguments(llvm_to_c_llvm_definitions NATIVE_COMMAND "${LLVM_DEFINITIONS}")

add_library(llvm_to_c_backend STATIC
    src/c_backend.cpp
    src/c_runtime_prelude.cpp
    src/c_type_emission.cpp)
target_include_directories(llvm_to_c_backend PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(llvm_to_c_backend SYSTEM PUBLIC ${LLVM_INCLUDE_DIRS})
target_compile_options(llvm_to_c_backend PUBLIC ${llvm_to_c_llvm_definitions})
target_compile_features(llvm_to_c_backend PUBLIC cxx_std_23)
target_link_libraries(llvm_to_c_backend PUBLIC ${llvm_to_c_llvm_libs})

add_executable(llvm_to_c src/llvm_to_c_main.cpp)
target_link_libraries(llvm_to_c PRIVATE llvm_to_c_backend)

option(MIPS_LLVM_TO_C_TESTS "Build independent converter tests" ON)
if(MIPS_LLVM_TO_C_TESTS)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_program(LLVM_TO_C_REFERENCE_CLANG NAMES clang-22 clang HINTS "${LLVM_TOOLS_BINARY_DIR}" REQUIRED)
    execute_process(COMMAND "${LLVM_TO_C_REFERENCE_CLANG}" --version
        RESULT_VARIABLE clang_version_status OUTPUT_VARIABLE clang_version
        ERROR_VARIABLE clang_version_error)
    if(NOT clang_version_status EQUAL 0 OR NOT clang_version MATCHES "clang version 22\\.")
        message(FATAL_ERROR "LLVM-to-C differential tests require Clang 22.x: ${clang_version}${clang_version_error}")
    endif()
    add_executable(llvm_to_c_iop_fixture ../tests_llvm_to_c/iop_fixture.cpp)
    target_link_libraries(llvm_to_c_iop_fixture PRIVATE mips_ir_lifter)
    # LLVM's SDK can set a directory-local static CRT preference. The
    # fixture links our parent-owned lifter, not LLVM, so inherit that
    # target's runtime selection (or CMake's default dynamic CRT).
    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        get_target_property(fixture_crt mips_ir_lifter MSVC_RUNTIME_LIBRARY)
        if(NOT DEFINED fixture_crt OR fixture_crt STREQUAL "fixture_crt-NOTFOUND")
            set(fixture_crt "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
        endif()
        set_property(TARGET llvm_to_c_iop_fixture PROPERTY MSVC_RUNTIME_LIBRARY "${fixture_crt}")
    endif()
    add_test(NAME llvm_to_c_differential COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests_llvm_to_c/test_backend.py"
        "$<TARGET_FILE:llvm_to_c>" "${LLVM_TO_C_REFERENCE_CLANG}"
        "$<TARGET_FILE:llvm_to_c_iop_fixture>")
endif()
