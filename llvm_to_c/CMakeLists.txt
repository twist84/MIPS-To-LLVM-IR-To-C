# Optional converter: ordinary PS2/PS1 builds do not require an LLVM SDK.
find_package(LLVM REQUIRED CONFIG)
if(LLVM_VERSION_MAJOR LESS 18)
    message(FATAL_ERROR "llvm_to_c requires LLVM 18 or newer")
endif()
llvm_map_components_to_libnames(llvm_to_c_llvm_libs core irreader support)
separate_arguments(llvm_to_c_llvm_definitions NATIVE_COMMAND "${LLVM_DEFINITIONS}")

add_library(llvm_to_c_backend STATIC src/c_backend.cpp)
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
    find_program(LLVM_TO_C_REFERENCE_CLANG NAMES clang-${LLVM_VERSION_MAJOR} clang REQUIRED)
    add_executable(llvm_to_c_iop_fixture ../tests_llvm_to_c/iop_fixture.cpp)
    target_link_libraries(llvm_to_c_iop_fixture PRIVATE mips_ir_lifter)
    add_test(NAME llvm_to_c_differential COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests_llvm_to_c/test_backend.py"
        "$<TARGET_FILE:llvm_to_c>" "${LLVM_TO_C_REFERENCE_CLANG}"
        "$<TARGET_FILE:llvm_to_c_iop_fixture>")
endif()
