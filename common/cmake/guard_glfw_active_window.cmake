# raylib 5.5's GLFW Win32 event pump reads the active HWND's "GLFW"
# property as a local _GLFWwindow*. SetParent across processes joins input
# queues; GetActiveWindow may consequently return another GLFW process's
# HWND. Resolve through this instance's own window list instead.
function(mips_guard_glfw_active_window source binary)
    if(NOT WIN32)
        return()
    endif()
    if(NOT TARGET glfw)
        message(FATAL_ERROR "Expected bundled GLFW target for Win32 window ownership guard")
    endif()
    set(original "${source}/src/external/glfw/src/win32_window.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" contents)
    set(old [=[    handle = GetActiveWindow();
    if (handle)
    {
        window = GetPropW(handle, L"GLFW");]=])
    set(new [=[    handle = GetActiveWindow();
    if (handle)
    {
        // The active input queue may be shared with a foreign process.
        // Never dereference another process's GLFW window property.
        for (window = _glfw.windowListHead; window; window = window->next)
        {
            if (window->win32.handle == handle)
                break;
        }]=])
    string(FIND "${contents}" "${old}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "Pinned GLFW active-window lookup changed; review ownership guard")
    endif()
    string(REPLACE "${old}" "${new}" patched "${contents}")
    set(generated "${binary}/mips_glfw_win32_window.c")
    file(CONFIGURE OUTPUT "${generated}" CONTENT "${patched}" @ONLY)
    get_target_property(sources glfw SOURCES)
    get_target_property(source_dir glfw SOURCE_DIR)
    set(replacement_sources)
    set(matches 0)
    foreach(item IN LISTS sources)
        get_filename_component(absolute "${item}" ABSOLUTE BASE_DIR "${source_dir}")
        if(absolute STREQUAL original)
            list(APPEND replacement_sources "${generated}")
            math(EXPR matches "${matches} + 1")
        else()
            list(APPEND replacement_sources "${item}")
        endif()
    endforeach()
    if(NOT matches EQUAL 1)
        message(FATAL_ERROR "Expected exactly one GLFW Win32 window translation unit")
    endif()
    set_property(TARGET glfw PROPERTY SOURCES "${replacement_sources}")
    message(STATUS "Native GLFW: active HWND lookup restricted to local window ownership")
endfunction()
