# Optional independent test consumer. No production target links this package.
find_package(EmotionEngineReference 0.1.0 EXACT CONFIG REQUIRED)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/revision.txt" reference_revision)
string(STRIP "${reference_revision}" reference_revision)
string(LENGTH "${reference_revision}" reference_revision_length)
if(NOT reference_revision_length EQUAL 40 OR NOT reference_revision MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "Invalid EmotionEngine-Reference revision pin")
endif()
add_executable(ee_reference_contract_test contract_test.cpp)
target_link_libraries(ee_reference_contract_test PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_contract_test PRIVATE cxx_std_23)
target_compile_definitions(ee_reference_contract_test PRIVATE EE_REFERENCE_EXPECTED_REVISION="${reference_revision}")
set_target_properties(ee_reference_contract_test PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(ee_reference_contract_test PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(ee_reference_contract_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ee_reference_contract COMMAND ee_reference_contract_test)

# Compile the actual CPU decoder implementation in isolation, avoiding
# ee_core, runtime dependencies, or a second implementation of the decoder.
set(r5900_decoder_root "${PROJECT_SOURCE_DIR}/r5900")
if(NOT EXISTS "${r5900_decoder_root}/src/ee/decoder.cpp")
    message(FATAL_ERROR "Reference decoder inventory requires git submodule update --init r5900")
endif()
add_executable(ee_reference_decoder_inventory decoder_inventory.cpp
    "${r5900_decoder_root}/src/ee/decoder.cpp")
target_include_directories(ee_reference_decoder_inventory PRIVATE "${r5900_decoder_root}/include/ee")
target_link_libraries(ee_reference_decoder_inventory PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_decoder_inventory PRIVATE cxx_std_23)
set_target_properties(ee_reference_decoder_inventory PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(ee_reference_decoder_inventory PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(ee_reference_decoder_inventory PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ee_reference_decoder_inventory
    COMMAND ee_reference_decoder_inventory "${CMAKE_CURRENT_BINARY_DIR}/decoder-inventory.tsv")

# Include the actual private VU0 decoder fragment in the test translation unit.
add_executable(ee_reference_vu_decoder_inventory vu_decoder_inventory.cpp)
target_include_directories(ee_reference_vu_decoder_inventory PRIVATE
    "${r5900_decoder_root}/include/ee" "${r5900_decoder_root}/src/runtime")
target_link_libraries(ee_reference_vu_decoder_inventory PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_vu_decoder_inventory PRIVATE cxx_std_23)
set_target_properties(ee_reference_vu_decoder_inventory PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    # The production VU state has intentional alignment padding (C4324).
    # Keep all other level-four diagnostics fatal for this consumer.
    target_compile_options(ee_reference_vu_decoder_inventory PRIVATE /W4 /WX /permissive- /wd4324)
else()
    target_compile_options(ee_reference_vu_decoder_inventory PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ee_reference_vu_decoder_inventory
    COMMAND ee_reference_vu_decoder_inventory "${CMAKE_CURRENT_BINARY_DIR}/vu-decoder-inventory.tsv")

# Same standalone runtime translation unit used by the production VU0
# JIT helper target; no full ee_core or LLVM link required.
add_executable(ee_reference_vu_runtime_test vu_runtime_test.cpp
    "${r5900_decoder_root}/src/runtime/ee_vu0.cpp")
target_include_directories(ee_reference_vu_runtime_test PRIVATE
    "${r5900_decoder_root}/include/ee" "${r5900_decoder_root}/src/runtime")
target_link_libraries(ee_reference_vu_runtime_test PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_vu_runtime_test PRIVATE cxx_std_23)
set_target_properties(ee_reference_vu_runtime_test PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    # The production VU state has intentional alignment padding (C4324).
    # Keep all other level-four diagnostics fatal for this consumer.
    target_compile_options(ee_reference_vu_runtime_test PRIVATE /W4 /WX /permissive- /wd4324)
else()
    target_compile_options(ee_reference_vu_runtime_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ee_reference_vu_runtime COMMAND ee_reference_vu_runtime_test)

# The VU1 lifter emits textual IR without linking LLVM or the runtime.
add_executable(ee_reference_vu1_lifter_test vu1_lifter_test.cpp
    "${r5900_decoder_root}/src/runtime/ee_vu1_ir.cpp")
target_include_directories(ee_reference_vu1_lifter_test PRIVATE
    "${r5900_decoder_root}/include/ee" "${r5900_decoder_root}/src/runtime")
target_link_libraries(ee_reference_vu1_lifter_test PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_vu1_lifter_test PRIVATE cxx_std_23)
set_target_properties(ee_reference_vu1_lifter_test PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(ee_reference_vu1_lifter_test PRIVATE /W4 /WX /permissive-)
    # Existing pinned lifter shadows a local at line 617 (C4456).
    # Scope the compatibility exception to this imported translation unit.
    set_property(SOURCE "${r5900_decoder_root}/src/runtime/ee_vu1_ir.cpp"
        APPEND PROPERTY COMPILE_OPTIONS /wd4456)
else()
    target_compile_options(ee_reference_vu1_lifter_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ee_reference_vu1_lifter COMMAND ee_reference_vu1_lifter_test)

# Valid synthetic ELF inputs compare the actual loader with the reference.
add_executable(ee_reference_elf_inventory elf_inventory.cpp
    "${r5900_decoder_root}/src/elf/elf_loader.cpp")
target_include_directories(ee_reference_elf_inventory PRIVATE "${r5900_decoder_root}/include/ee")
target_link_libraries(ee_reference_elf_inventory PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_elf_inventory PRIVATE cxx_std_23)
set_target_properties(ee_reference_elf_inventory PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    # Existing aligned production state header, as in the VU consumers.
    target_compile_options(ee_reference_elf_inventory PRIVATE /W4 /WX /permissive- /wd4324)
    # The pinned loader uses portable std::fopen. Scope the MSVC CRT
    # compatibility definition to the imported loader in this directory.
    set_property(SOURCE "${r5900_decoder_root}/src/elf/elf_loader.cpp"
        APPEND PROPERTY COMPILE_DEFINITIONS _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(ee_reference_elf_inventory PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ee_reference_elf_inventory COMMAND ee_reference_elf_inventory)

# Real IOP loader and CPU/RAM implementation; no EE core or LLVM.
set(reference_iop_root "${r5900_decoder_root}/src/iop")
add_executable(ee_reference_sony_module_test sony_module_test.cpp
    "${reference_iop_root}/irx_loader.cpp"
    "${reference_iop_root}/iop_cpu.cpp"
    "${reference_iop_root}/iop_hw.cpp"
    "${reference_iop_root}/iop_aot.cpp"
    "${reference_iop_root}/iop_memory_card.cpp"
    "${reference_iop_root}/iop_spu2.cpp")
target_include_directories(ee_reference_sony_module_test PRIVATE "${reference_iop_root}")
target_link_libraries(ee_reference_sony_module_test PRIVATE ee_reference::ee_reference ${CMAKE_DL_LIBS})
target_compile_features(ee_reference_sony_module_test PRIVATE cxx_std_23)
set_target_properties(ee_reference_sony_module_test PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    # Match the production IOP library's MSVC warning and CRT policy.
    target_compile_options(ee_reference_sony_module_test PRIVATE /W3 /WX /permissive-)
    target_compile_definitions(ee_reference_sony_module_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(ee_reference_sony_module_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ee_reference_sony_module COMMAND ee_reference_sony_module_test)

# Read-only reference entry observations and actual production CFGs.
add_executable(ee_reference_discovery_test discovery_test.cpp
    "${r5900_decoder_root}/src/elf/elf_loader.cpp"
    "${r5900_decoder_root}/src/ee/decoder.cpp"
    "${r5900_decoder_root}/src/ee/function_analyzer.cpp")
target_include_directories(ee_reference_discovery_test PRIVATE "${r5900_decoder_root}/include/ee")
target_link_libraries(ee_reference_discovery_test PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_discovery_test PRIVATE cxx_std_23)
set_target_properties(ee_reference_discovery_test PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(ee_reference_discovery_test PRIVATE /W3 /WX /permissive-)
else()
    target_compile_options(ee_reference_discovery_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ee_reference_discovery COMMAND ee_reference_discovery_test)

# Aggregate-only bounded residual observations; never changes discovery.
add_executable(ee_reference_residual_review residual_review.cpp)
target_link_libraries(ee_reference_residual_review PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_residual_review PRIVATE cxx_std_23)
set_target_properties(ee_reference_residual_review PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(ee_reference_residual_review PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(ee_reference_residual_review PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# Read-only caller observations from production-validated decoded prefixes.
add_executable(ee_reference_direct_call_review direct_call_review.cpp)
target_link_libraries(ee_reference_direct_call_review PRIVATE ee_reference::ee_reference)
target_compile_features(ee_reference_direct_call_review PRIVATE cxx_std_23)
set_target_properties(ee_reference_direct_call_review PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(ee_reference_direct_call_review PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(ee_reference_direct_call_review PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# Execution comparisons require the real production core. The independent
# decoder-only configuration remains usable without building that core.
if(TARGET ee_core)
    add_executable(ee_reference_vu1_execution_test vu1_execution_test.cpp)
    target_include_directories(ee_reference_vu1_execution_test PRIVATE
        "${r5900_decoder_root}/src/runtime")
    target_link_libraries(ee_reference_vu1_execution_test PRIVATE ee_core ee_reference::ee_reference)
    target_compile_features(ee_reference_vu1_execution_test PRIVATE cxx_std_23)
    set_target_properties(ee_reference_vu1_execution_test PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(ee_reference_vu1_execution_test PRIVATE /W4 /WX /permissive-)
    else()
        target_compile_options(ee_reference_vu1_execution_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME ee_reference_vu1_execution COMMAND ee_reference_vu1_execution_test)

    add_executable(ee_reference_scalar_execution_test scalar_execution_test.cpp)
    target_include_directories(ee_reference_scalar_execution_test PRIVATE
        "${r5900_decoder_root}/include/ee" "${r5900_decoder_root}/src/runtime")
    target_link_libraries(ee_reference_scalar_execution_test PRIVATE ee_core ee_reference::ee_reference)
    target_compile_features(ee_reference_scalar_execution_test PRIVATE cxx_std_23)
    set_target_properties(ee_reference_scalar_execution_test PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        # Intentional alignment padding in the existing production state.
        target_compile_options(ee_reference_scalar_execution_test PRIVATE /W4 /WX /permissive- /wd4324)
    else()
        target_compile_options(ee_reference_scalar_execution_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME ee_reference_scalar_execution COMMAND ee_reference_scalar_execution_test)
endif()

# Opt-in native execution of unmodified IR emitted by the production builder.
option(MIPS_BUILD_EE_REFERENCE_NATIVE_SCALAR "Compile and execute the scalar reference IR fixture" OFF)
if(MIPS_BUILD_EE_REFERENCE_NATIVE_SCALAR)
    if(NOT TARGET ee_core)
        message(FATAL_ERROR "Native scalar reference comparison requires MIPS_BUILD_R5900=ON")
    endif()
    find_program(EE_REFERENCE_CLANG NAMES clang REQUIRED)
    add_executable(ee_reference_scalar_native_fixture scalar_native_fixture.cpp)
    target_link_libraries(ee_reference_scalar_native_fixture PRIVATE ee_core)
    target_include_directories(ee_reference_scalar_native_fixture PRIVATE
        "${r5900_decoder_root}/include/ee" "${r5900_decoder_root}/src/llvm"
        "${r5900_decoder_root}/src/runtime")
    target_compile_features(ee_reference_scalar_native_fixture PRIVATE cxx_std_23)
    set_target_properties(ee_reference_scalar_native_fixture PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(ee_reference_scalar_native_fixture PRIVATE /W4 /WX /permissive- /wd4324)
    else()
        target_compile_options(ee_reference_scalar_native_fixture PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()

    set(native_dir "${CMAKE_CURRENT_BINARY_DIR}/scalar-native")
    set(native_header "${native_dir}/scalar_native_entries.h")
    set(native_ir)
    foreach(index RANGE 0 1290)
        list(APPEND native_ir "${native_dir}/scalar_guest_${index}.ll")
    endforeach()
    add_custom_command(OUTPUT "${native_header}" ${native_ir}
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${native_dir}"
        COMMAND $<TARGET_FILE:ee_reference_scalar_native_fixture> "${native_dir}"
        DEPENDS ee_reference_scalar_native_fixture
        VERBATIM)
    add_custom_target(ee_reference_scalar_native_ir DEPENDS "${native_header}" ${native_ir})

    foreach(level IN ITEMS 0 3)
        set(native_objects)
        set(native_level_dir "${native_dir}/O${level}")
        foreach(index RANGE 0 1290)
            set(native_source "${native_dir}/scalar_guest_${index}.ll")
            set(native_object "${native_level_dir}/scalar_guest_${index}${CMAKE_CXX_OUTPUT_EXTENSION}")
            add_custom_command(OUTPUT "${native_object}"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${native_level_dir}"
                COMMAND "${EE_REFERENCE_CLANG}" "-O${level}" -Werror -Wno-override-module -c
                    "${native_source}" -o "${native_object}"
                DEPENDS "${native_source}"
                VERBATIM)
            set_source_files_properties("${native_object}" PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)
            list(APPEND native_objects "${native_object}")
        endforeach()
        set(native_target "ee_reference_scalar_native_o${level}")
        add_executable("${native_target}" scalar_execution_test.cpp "${native_header}" ${native_objects})
        add_dependencies("${native_target}" ee_reference_scalar_native_ir)
        target_link_libraries("${native_target}" PRIVATE ee_core ee_reference::ee_reference)
        target_include_directories("${native_target}" PRIVATE "${native_dir}"
            "${r5900_decoder_root}/include/ee" "${r5900_decoder_root}/src/runtime")
        target_compile_definitions("${native_target}" PRIVATE EE_REFERENCE_NATIVE_SCALAR)
        target_compile_features("${native_target}" PRIVATE cxx_std_23)
        set_target_properties("${native_target}" PROPERTIES CXX_EXTENSIONS OFF)
        if(MSVC)
            target_compile_options("${native_target}" PRIVATE /W4 /WX /permissive- /wd4324)
        else()
            target_compile_options("${native_target}" PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
        add_test(NAME "${native_target}" COMMAND "${native_target}")
    endforeach()
endif()
