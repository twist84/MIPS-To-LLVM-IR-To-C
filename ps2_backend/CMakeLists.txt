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

add_library(ps2_backend STATIC src/disc.cpp src/sha256.cpp src/layout.cpp src/options.cpp src/session.cpp src/pnach.cpp src/projection.cpp src/catalogue.cpp src/json.cpp src/inventory.cpp src/provenance.cpp)
target_include_directories(ps2_backend PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(ps2_backend PUBLIC cxx_std_23)
target_link_libraries(ps2_backend PUBLIC nlohmann_json::nlohmann_json)

add_executable(ps2_backend_cli src/main.cpp)
target_link_libraries(ps2_backend_cli PRIVATE ps2_backend)

foreach(target IN ITEMS ps2_backend ps2_backend_cli)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF COMPILE_WARNING_AS_ERROR ON)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()
if(MINGW)
    target_link_options(ps2_backend_cli PRIVATE -municode)
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME ps2_backend_boot_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_boot.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_layout_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_layout.py" "$<TARGET_FILE:ps2_backend_cli>")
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
    add_test(NAME ps2_backend_inventory_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_inventory.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_matched_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_matched.py" "$<TARGET_FILE:ps2_backend_cli>")
    add_test(NAME ps2_backend_provenance_differential
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_provenance.py" "$<TARGET_FILE:ps2_backend_cli>")
endif()
