#include "mips/win32_window.h"

#define CloseWindow mips_raylib_close_window
#include <raylib.h>
#undef CloseWindow

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>

// Win32 and raylib both declare CloseWindow/ShowCursor. Rename those
// unused Win32 declarations while reading windows.h and prevent its
// min/max macros from corrupting standard C++ numeric_limits.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI
#endif
#define CloseWindow Win32CloseWindow
#define ShowCursor Win32ShowCursor
#include <windows.h>
#undef CloseWindow
#undef ShowCursor

namespace mips
{
c_win32_window::~c_win32_window()
{
    close();
}

bool c_win32_window::open(int initial_width, int initial_height,
    const char* title, const char* parent_string)
{
    if (m_window_handle != nullptr)
    {
        return true;
    }

    HWND parent_handle = nullptr;
    if (parent_string != nullptr && parent_string[0] != '\0')
    {
        errno = 0;
        char* end = nullptr;
        const unsigned long long parsed = std::strtoull(
            parent_string, &end, 10);
        if (errno != 0 || end == parent_string || *end != '\0' ||
            parsed == 0u ||
            parsed > std::numeric_limits<uintptr_t>::max())
        {
            std::fprintf(stderr, "raylib: invalid embedded parent HWND\n");
            return false;
        }
        parent_handle = reinterpret_cast<HWND>(
            static_cast<uintptr_t>(parsed));
        RECT parent_rect{};
        if (!IsWindow(parent_handle) ||
            !GetClientRect(parent_handle, &parent_rect) ||
            parent_rect.right <= parent_rect.left ||
            parent_rect.bottom <= parent_rect.top)
        {
            std::fprintf(stderr,
                "raylib: embedded parent HWND is not a live viewport\n");
            return false;
        }
        initial_width = parent_rect.right - parent_rect.left;
        initial_height = parent_rect.bottom - parent_rect.top;
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(initial_width, initial_height, title);
    if (!IsWindowReady())
    {
        std::fprintf(stderr, "raylib: failed to initialize window\n");
        return false;
    }

    void* hwnd = GetWindowHandle();
    const int width = GetRenderWidth();
    const int height = GetRenderHeight();
    if (hwnd == nullptr || width <= 0 || height <= 0)
    {
        std::fprintf(stderr, "raylib: invalid Win32 window or framebuffer\n");
        mips_raylib_close_window();
        return false;
    }

    if (parent_handle != nullptr)
    {
        HWND child_handle = static_cast<HWND>(hwnd);
        const LONG_PTR style = GetWindowLongPtrW(
            child_handle, GWL_STYLE);
        SetWindowLongPtrW(
            child_handle, GWL_STYLE,
            (style & ~(static_cast<LONG_PTR>(
                WS_POPUP | WS_CAPTION | WS_THICKFRAME |
                WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU))) |
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS);
        SetLastError(ERROR_SUCCESS);
        const HWND old_parent = SetParent(child_handle, parent_handle);
        if (old_parent == nullptr && GetLastError() != ERROR_SUCCESS)
        {
            std::fprintf(stderr, "raylib: SetParent failed error=%lu\n",
                static_cast<unsigned long>(GetLastError()));
            mips_raylib_close_window();
            return false;
        }
        RECT parent_rect{};
        if (!GetClientRect(parent_handle, &parent_rect) ||
            !SetWindowPos(
                child_handle, nullptr, 0, 0,
                parent_rect.right - parent_rect.left,
                parent_rect.bottom - parent_rect.top,
                SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED |
                    SWP_SHOWWINDOW))
        {
            std::fprintf(stderr, "raylib: could not size embedded viewport\n");
            mips_raylib_close_window();
            return false;
        }
        m_parent_window_handle = parent_handle;
    }

    m_window_handle = hwnd;
    return true;
}

void c_win32_window::close()
{
    if (m_window_handle != nullptr)
    {
        mips_raylib_close_window();
        m_window_handle = nullptr;
        m_parent_window_handle = nullptr;
    }
}

bool c_win32_window::sync_embedded_size()
{
    if (m_parent_window_handle != nullptr)
    {
        HWND parent_handle = static_cast<HWND>(m_parent_window_handle);
        HWND child_handle = static_cast<HWND>(m_window_handle);
        if (!IsWindow(parent_handle) || !IsWindow(child_handle))
        {
            return false;
        }
        RECT parent_rect{};
        RECT child_rect{};
        if (GetClientRect(parent_handle, &parent_rect) &&
            GetClientRect(child_handle, &child_rect))
        {
            const int width = parent_rect.right - parent_rect.left;
            const int height = parent_rect.bottom - parent_rect.top;
            if (width > 0 && height > 0 &&
                (width != child_rect.right - child_rect.left ||
                 height != child_rect.bottom - child_rect.top))
            {
                SetWindowPos(child_handle, nullptr, 0, 0, width, height,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
    }
    return true;
}

void c_win32_window::poll_events()
{
    PollInputEvents();
    if (!embedded() && IsKeyPressed(KEY_F11))
    {
        ToggleBorderlessWindowed();
    }
}

bool c_win32_window::should_close() const
{
    return WindowShouldClose();
}

s_win32_window_surface c_win32_window::surface() const
{
    auto* hwnd = static_cast<HWND>(m_window_handle);
    return {hwnd, reinterpret_cast<void*>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE)),
        GetRenderWidth(), GetRenderHeight()};
}

s_framebuffer_size c_win32_window::framebuffer_size() const
{
    return {GetRenderWidth(), GetRenderHeight()};
}
}
