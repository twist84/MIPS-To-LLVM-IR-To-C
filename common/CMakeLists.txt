add_library(mips_ir_lifter STATIC
    src/ir_lifter.cpp
    src/ir_runtime_helpers.cpp
    src/ir_module_dispatch.cpp
    src/ir_instruction_emitter.cpp)
target_include_directories(mips_ir_lifter PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(mips_ir_lifter PUBLIC cxx_std_23)
set_target_properties(mips_ir_lifter PROPERTIES
    CXX_EXTENSIONS OFF
    COMPILE_WARNING_AS_ERROR ON)

if(MSVC)
    target_compile_options(mips_ir_lifter PRIVATE /W4 /permissive-)
else()
    target_compile_options(mips_ir_lifter PRIVATE -Wall -Wextra -Wpedantic)
endif()

function(mips_add_pcm_output raylib_source generated_dir)
    if(TARGET mips_pcm_output)
        return()
    endif()

    find_package(Threads REQUIRED)
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/cmake/prepare_raudio.cmake")
    mips_prepare_raudio("${raylib_source}" "${generated_dir}" raudio_source)
    add_library(mips_raudio STATIC "${raudio_source}")
    set_target_properties(mips_raudio PROPERTIES C_EXTENSIONS ON)
    target_compile_definitions(mips_raudio PRIVATE RAUDIO_STANDALONE
        SUPPORT_MODULE_RAUDIO AUDIO_DEVICE_SAMPLE_RATE=48000)
    target_include_directories(mips_raudio PUBLIC "${generated_dir}"
        PRIVATE "${raylib_source}/src")
    target_link_libraries(mips_raudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
    if(WIN32)
        target_compile_definitions(mips_raudio PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(mips_raudio PUBLIC winmm ole32 uuid)
    elseif(APPLE)
        target_link_libraries(mips_raudio PUBLIC "-framework CoreAudio"
            "-framework AudioToolbox" "-framework CoreFoundation")
    elseif(UNIX)
        target_link_libraries(mips_raudio PUBLIC m)
    endif()

    add_library(mips_pcm_output STATIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/src/pcm_output.cpp")
    target_include_directories(mips_pcm_output PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include")
    target_compile_features(mips_pcm_output PUBLIC cxx_std_23)
    set_target_properties(mips_pcm_output PROPERTIES COMPILE_WARNING_AS_ERROR ON)
    target_link_libraries(mips_pcm_output PRIVATE mips_raudio)
endfunction()

function(mips_add_win32_window raylib_source raylib_binary)
    if(TARGET mips_win32_window)
        return()
    endif()

    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/cmake/configure_raylib_window.cmake")
    mips_configure_raylib_window("${raylib_source}" "${raylib_binary}")
    add_library(mips_win32_window STATIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/src/win32_window.cpp")
    target_include_directories(mips_win32_window PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include")
    target_compile_features(mips_win32_window PUBLIC cxx_std_23)
    set_target_properties(mips_win32_window PROPERTIES COMPILE_WARNING_AS_ERROR ON)
    target_link_libraries(mips_win32_window PUBLIC raylib)
endfunction()
