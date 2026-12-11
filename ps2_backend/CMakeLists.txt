include(FetchContent)
# Pin the upstream single-header version; all fetched files stay in _deps.
set(JSON_MultipleHeaders OFF CACHE BOOL "Use the amalgamated JSON header" FORCE)
set(JSON_BuildTests OFF CACHE BOOL "Disable upstream JSON tests" FORCE)
set(JSON_Install OFF CACHE BOOL "Disable upstream JSON install" FORCE)
set(JSON_SystemInclude ON CACHE BOOL "Treat upstream JSON headers as system headers" FORCE)
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG 55f93686c01528224f448c19128836e7df245f72 # v3.12.0
    SYSTEM
)
FetchContent_MakeAvailable(nlohmann_json)

# Discover LLVM before creating any target that will link against it.
# LLVMConfig.cmake sets the SDK's directory-local CRT preference.
if(MIPS_BUILD_PS2_BACKEND_LLVM)
    find_package(LLVM REQUIRED CONFIG)
    if(NOT LLVM_VERSION_MAJOR EQUAL 22)
        message(FATAL_ERROR "Native PS2 object emission requires LLVM 22.x")
    endif()
    if(WIN32)
        include("${CMAKE_CURRENT_SOURCE_DIR}/../ee_orc/relocate_llvm_dia.cmake")
        ee_orc_relocate_dia()
    endif()
endif()

add_library(ps2_backend STATIC src/disc.cpp src/sha256.cpp src/layout.cpp src/options.cpp src/session.cpp src/session_request.cpp src/pnach.cpp src/projection.cpp src/catalogue.cpp src/json.cpp src/inventory.cpp src/inventory_file.cpp src/inventory_backup.cpp src/inventory_matched.cpp src/inventory_incremental.cpp src/provenance.cpp src/link_plan.cpp src/file_lock.cpp src/process.cpp src/live_miss.cpp src/append_publication.cpp src/data_patch.cpp src/settings.cpp src/direct.cpp src/direct_preparation.cpp src/direct_options.cpp src/direct_outputs.cpp src/iop_catalogue.cpp src/sibling_tables.cpp src/iop_capture.cpp src/vu1_capture.cpp src/binary_accounting.cpp src/function_ownership.cpp src/ir_diagnostics.cpp src/ir_overlap.cpp src/discovery_evidence.cpp src/object_audit.cpp src/runtime_report.cpp src/runtime_timing.cpp src/runtime_capture.cpp src/ee_pc_profile.cpp src/ee_ir_profile_receipt.cpp src/ee_ir_training_replay.cpp src/vu1_worker_profile.cpp src/m2_dispatch_trace.cpp src/ee_instruction_trace.cpp src/vu0_trace.cpp)
target_include_directories(ps2_backend PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(ps2_backend PUBLIC cxx_std_23)
find_package(Threads REQUIRED)
target_link_libraries(ps2_backend PUBLIC nlohmann_json::nlohmann_json PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(ps2_backend PRIVATE bcrypt crypt32)
endif()

add_executable(ps2_backend_cli src/main.cpp src/standalone_cli_diagnostics.cpp src/standalone_cli_maintenance.cpp src/standalone_cli_session.cpp src/standalone_cli_patch.cpp)
target_link_libraries(ps2_backend_cli PRIVATE ps2_backend)

foreach(target IN ITEMS ps2_backend ps2_backend_cli)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF COMPILE_WARNING_AS_ERROR ON)
    if(WIN32)
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()
if(MINGW)
    target_link_options(ps2_backend_cli PRIVATE -municode)
endif()

if(NOT DEFINED BUILD_TESTING OR BUILD_TESTING)
    add_executable(ps2_backend_artifact_guard_test tests/artifact_guard.cpp)
    target_link_libraries(ps2_backend_artifact_guard_test PRIVATE ps2_backend)
    add_executable(ps2_backend_private_utilities_test tests/private_utilities.cpp)
    target_compile_features(ps2_backend_private_utilities_test PRIVATE cxx_std_23)
    target_link_libraries(ps2_backend_private_utilities_test PRIVATE ps2_backend)
    add_executable(ps2_backend_ee_ir_profile_receipt_test tests/ee_ir_profile_receipt.cpp)
    target_link_libraries(ps2_backend_ee_ir_profile_receipt_test PRIVATE ps2_backend)
    add_test(NAME ps2_backend_ee_ir_profile_receipt COMMAND ps2_backend_ee_ir_profile_receipt_test)
    add_executable(ps2_backend_ee_ir_training_replay_test tests/ee_ir_training_replay.cpp)
    target_link_libraries(ps2_backend_ee_ir_training_replay_test PRIVATE ps2_backend)
    add_test(NAME ps2_backend_ee_ir_training_replay COMMAND ps2_backend_ee_ir_training_replay_test)
    foreach(target IN ITEMS ps2_backend_artifact_guard_test ps2_backend_private_utilities_test ps2_backend_ee_ir_profile_receipt_test ps2_backend_ee_ir_training_replay_test)
        set_target_properties(${target} PROPERTIES
            CXX_EXTENSIONS OFF COMPILE_WARNING_AS_ERROR ON)
        if(WIN32)
            target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        endif()
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endforeach()
    add_test(NAME ps2_backend_private_utilities COMMAND ps2_backend_private_utilities_test)
    add_test(NAME ps2_backend_artifact_guard
        COMMAND ps2_backend_artifact_guard_test "${CMAKE_CURRENT_BINARY_DIR}/artifact-guard-fixture")
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)

if(MIPS_BUILD_PS2_BACKEND_ARCHIVE)
    find_package(LibArchive 3.7 REQUIRED)
    add_executable(ps2_backend_archive_cli src/archive_main.cpp src/archive_recovery.cpp src/archive_observation.cpp)
    target_link_libraries(ps2_backend_archive_cli PRIVATE ps2_backend LibArchive::LibArchive)
    set_target_properties(ps2_backend_archive_cli PROPERTIES CXX_EXTENSIONS OFF COMPILE_WARNING_AS_ERROR ON)
    if(WIN32)
        target_compile_definitions(ps2_backend_archive_cli PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    if(MSVC)
        target_compile_options(ps2_backend_archive_cli PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(ps2_backend_archive_cli PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(MINGW)
        target_link_options(ps2_backend_archive_cli PRIVATE -municode)
    endif()
    if(Python3_Interpreter_FOUND)
        add_test(NAME ps2_backend_archive
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_archive.py" "$<TARGET_FILE:ps2_backend_archive_cli>")
        add_test(NAME ps2_backend_runtime_archive
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runtime_archive.py" "$<TARGET_FILE:ps2_backend_archive_cli>")
    endif()
endif()

if(Python3_Interpreter_FOUND)
    add_test(NAME ps2_backend_evidence_archive
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_evidence_archive.py" "${CMAKE_COMMAND}")
    add_test(NAME ps2_backend_ee_ir_pgo_inputs
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ee_ir_pgo_inputs.py")
    add_test(NAME ps2_backend_host_pgo_identity
        COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_host_pgo_identity.cmake")
    add_test(NAME ps2_backend_host_pgo_evidence
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_host_pgo.py")
    add_test(NAME ps2_backend_boot_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_boot.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_layout_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_layout.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_sibling_tables
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sibling_tables.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_object_audit
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_object_audit.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_discovery_evidence
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_discovery_evidence.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_vu0_trace
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_vu0_trace.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_ee_instruction_trace
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ee_instruction_trace.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_m2_dispatch_trace
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_m2_dispatch_trace.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_vu1_worker_profile
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_vu1_worker_profile.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_ee_pc_profile
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ee_pc_profile.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_runtime_capture
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runtime_capture.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_runtime_timing
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runtime_timing.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_runtime_report
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runtime_report.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_ir_overlap
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ir_overlap.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_ir_diagnostics
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ir_diagnostics.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_function_ownership
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_function_ownership.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_binary_accounting
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_binary_accounting.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_vu1_capture
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_vu1_capture.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_iop_capture
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_iop_capture.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_iop_catalogue
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_iop_catalogue.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_direct_preparation
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_direct_preparation.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_direct_runner
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_direct_runner.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_settings_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_settings.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_options_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_options.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_session_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_session.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_pnach_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_pnach.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_projection_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_projection.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_ir_backup_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ir_backup.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_inventory_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_inventory.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_matched_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_matched.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_provenance_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_provenance.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_process
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_process.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_link_plan_differential
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_link_plan.py" "$<TARGET_FILE:ps2_backend_cli>")
endif()

if(MIPS_BUILD_PS2_BACKEND_LLVM)
    llvm_map_components_to_libnames(ps2_backend_llvm_libs core asmparser support native passes)
    separate_arguments(ps2_backend_llvm_definitions NATIVE_COMMAND "${LLVM_DEFINITIONS}")
    find_package(Threads REQUIRED)
    add_library(ps2_backend_llvm STATIC src/native_emit.cpp src/native_batch.cpp src/native_link.cpp src/native_generation.cpp src/native_activation.cpp src/native_session_admission.cpp src/native_session_discovery.cpp src/native_session_finalisation.cpp src/native_session_patch.cpp src/native_selection.cpp src/native_preparation.cpp src/native_replacement.cpp src/native_patch_certification.cpp src/native_patch_ownership.cpp src/native_patch_compilation.cpp src/native_patch_stage.cpp src/native_patch_live.cpp src/native_patch_lift.cpp src/native_direct_session.cpp src/native_iop.cpp src/native_vu1.cpp)
    target_link_libraries(ps2_backend_llvm PUBLIC ps2_backend PRIVATE ${ps2_backend_llvm_libs} Threads::Threads)
    target_include_directories(ps2_backend_llvm SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
    target_compile_options(ps2_backend_llvm PRIVATE ${ps2_backend_llvm_definitions})
    add_executable(ps2_backend_llvm_cli src/native_emit_main.cpp src/native_cli_diagnostics.cpp src/native_cli_emission.cpp src/native_cli_maintenance.cpp src/native_cli_session.cpp)
    target_link_libraries(ps2_backend_llvm_cli PRIVATE ps2_backend_llvm)
    foreach(target IN ITEMS ps2_backend_llvm ps2_backend_llvm_cli)
        set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF COMPILE_WARNING_AS_ERROR ON)
        if(WIN32)
            target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        endif()
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endforeach()
    if(MINGW)
        target_link_options(ps2_backend_llvm_cli PRIVATE -municode)
    endif()
    # Separate SDK-linked evidence reader: the existing emitter/CLI does
    # not acquire an additional profile-data dependency or launch authority.
    llvm_map_components_to_libnames(ps2_backend_ee_ir_profile_libs profiledata support core irreader passes instrumentation targetparser object)
    add_library(ps2_backend_ee_ir_profile STATIC src/ee_ir_indexed_profile.cpp src/ee_ir_pgo_layout.cpp src/ee_ir_aot_layout.cpp src/ee_ir_aot_training.cpp src/ee_ir_aot_object.cpp src/ee_ir_aot_batch.cpp src/ee_ir_aot_link_plan.cpp src/ee_ir_aot_link.cpp)
    target_link_libraries(ps2_backend_ee_ir_profile PUBLIC ps2_backend PRIVATE ${ps2_backend_ee_ir_profile_libs})
    target_include_directories(ps2_backend_ee_ir_profile SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
    target_compile_options(ps2_backend_ee_ir_profile PRIVATE ${ps2_backend_llvm_definitions})
    set(profile_targets ps2_backend_ee_ir_profile)
    if(NOT DEFINED BUILD_TESTING OR BUILD_TESTING)
        add_executable(ps2_backend_ee_ir_indexed_profile_test tests/ee_ir_indexed_profile.cpp)
        target_link_libraries(ps2_backend_ee_ir_indexed_profile_test PRIVATE ps2_backend_ee_ir_profile ${ps2_backend_ee_ir_profile_libs})
        target_include_directories(ps2_backend_ee_ir_indexed_profile_test SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
        target_compile_options(ps2_backend_ee_ir_indexed_profile_test PRIVATE ${ps2_backend_llvm_definitions})
        add_test(NAME ps2_backend_ee_ir_indexed_profile COMMAND ps2_backend_ee_ir_indexed_profile_test)
        find_program(ee_ir_layout_clang NAMES clang-22 clang HINTS "${LLVM_TOOLS_BINARY_DIR}" REQUIRED)
        add_test(NAME ps2_backend_ee_ir_aot_layout COMMAND "${CMAKE_COMMAND}"
            "-DCLANG=${ee_ir_layout_clang}" "-DDRIVER=$<TARGET_FILE:ps2_backend_ee_ir_indexed_profile_test>"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/ee-ir-aot-layout"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ee_ir_aot_layout.cmake")
        list(APPEND profile_targets ps2_backend_ee_ir_indexed_profile_test)
    endif()
    foreach(target IN LISTS profile_targets)
        set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF COMPILE_WARNING_AS_ERROR ON)
        if(WIN32)
            target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        endif()
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endforeach()
    if(Python3_Interpreter_FOUND)
        find_program(PS2_BACKEND_CLANG NAMES clang-22 clang HINTS "${LLVM_TOOLS_BINARY_DIR}" REQUIRED)
        add_test(NAME ps2_backend_native_emit
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_native_emit.py"
                "$<TARGET_FILE:ps2_backend_llvm_cli>" "${PS2_BACKEND_CLANG}")
        add_test(NAME ps2_backend_native_batch
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_native_batch.py"
                "$<TARGET_FILE:ps2_backend_llvm_cli>" "${PS2_BACKEND_CLANG}")
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../r5900/src/runtime/ee_dispatch_data_glue.cpp")
            find_program(PS2_BACKEND_CLANGXX NAMES clang++-22 clang++ HINTS "${LLVM_TOOLS_BINARY_DIR}" REQUIRED)
            add_test(NAME ps2_backend_native_link
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_native_link.py"
                    "$<TARGET_FILE:ps2_backend_llvm_cli>" "${PS2_BACKEND_CLANGXX}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/../r5900")
        endif()
    endif()
endif()
