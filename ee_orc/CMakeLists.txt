# Optional native ORC bridge; do not include LLVM SDK headers in the
# R5900 textual emitter's llvm namespace or link LLVM into ordinary builds.
find_package(LLVM REQUIRED CONFIG)
if(NOT LLVM_VERSION_MAJOR EQUAL 22)
    message(FATAL_ERROR "EE native JIT requires LLVM 22.x")
endif()
if(WIN32)
    include("${CMAKE_CURRENT_SOURCE_DIR}/relocate_llvm_dia.cmake")
    ee_orc_relocate_dia()
endif()
llvm_map_components_to_libnames(ee_orc_llvm_libs core irreader support orcjit native)
separate_arguments(ee_orc_llvm_definitions NATIVE_COMMAND "${LLVM_DEFINITIONS}")
add_library(ee_orc_native SHARED ee_orc_native.cpp)
target_include_directories(ee_orc_native SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_compile_options(ee_orc_native PRIVATE ${ee_orc_llvm_definitions})
target_compile_features(ee_orc_native PRIVATE cxx_std_23)
target_link_libraries(ee_orc_native PRIVATE ${ee_orc_llvm_libs})
set_target_properties(ee_orc_native PROPERTIES
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
target_compile_definitions(ee_orc_native PRIVATE EE_ORC_BUILD)
add_executable(ee_orc_native_test test_ee_orc_native.cpp)
target_compile_features(ee_orc_native_test PRIVATE cxx_std_23)
target_link_libraries(ee_orc_native_test PRIVATE ee_orc_native)
add_test(NAME ee_orc_native COMMAND ee_orc_native_test)

# Explicit development probe; the normal bridge and production bootstrap do
# not need the compiler-rt instrumentation runtime or additional tools.
option(EE_ORC_ENABLE_IR_PGO_PREFLIGHT "Test native IR PGO and ORC profile use" OFF)
if(EE_ORC_ENABLE_IR_PGO_PREFLIGHT)
    llvm_map_components_to_libnames(ee_orc_pgo_libs passes instrumentation profiledata)
    target_link_libraries(ee_orc_native PRIVATE ${ee_orc_pgo_libs})
    target_compile_definitions(ee_orc_native PRIVATE EE_ORC_EXPERIMENTAL_IR_PGO)
    find_program(ee_pgo_clang NAMES clang-22 clang HINTS "${LLVM_TOOLS_BINARY_DIR}" REQUIRED)
    find_program(ee_pgo_profdata NAMES llvm-profdata-22 llvm-profdata HINTS "${LLVM_TOOLS_BINARY_DIR}" REQUIRED)
    add_executable(ee_ir_pgo_preflight_driver test_ee_ir_pgo.cpp)
    target_compile_features(ee_ir_pgo_preflight_driver PRIVATE cxx_std_23)
    target_compile_definitions(ee_ir_pgo_preflight_driver PRIVATE EE_ORC_EXPERIMENTAL_IR_PGO)
    target_link_libraries(ee_ir_pgo_preflight_driver PRIVATE ee_orc_native ${CMAKE_DL_LIBS})
    add_test(NAME ee_ir_pgo_preflight
        COMMAND "${CMAKE_COMMAND}"
            "-DCLANG=${ee_pgo_clang}" "-DPROFDATA=${ee_pgo_profdata}"
            "-DDRIVER=$<TARGET_FILE:ee_ir_pgo_preflight_driver>"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/ir-pgo-preflight"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/test_ee_ir_pgo.cmake")
endif()
