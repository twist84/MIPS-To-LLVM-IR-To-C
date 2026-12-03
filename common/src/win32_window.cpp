#include "mips/win32_window.h"

#define CloseWindow mips_raylib_close_window
#include <raylib.h>
#undef CloseWindow

#include <algorithm>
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
namespace
{
constexpr wchar_t k_aspect_property[] = L"MipsWindowPresentationAspect";

s_framebuffer_size fit_aspect(const s_win32_window_aspect& aspect, int width, int height)
{
    return aspect.m_fit != nullptr ?
        aspect.m_fit(width, height, aspect.m_width, aspect.m_height) :
        s_framebuffer_size{width, height};
}

s_framebuffer_size nonclient_size(HWND window_handle)
{
    RECT outer{}, client{};
    if (!GetWindowRect(window_handle, &outer) || !GetClientRect(window_handle, &client))
    {
        return {0, 0};
    }
    return {static_cast<int>((outer.right - outer.left) - (client.right - client.left)),
        static_cast<int>((outer.bottom - outer.top) - (client.bottom - client.top))};
}

bool standalone_windowed(HWND window_handle)
{
    return !IsZoomed(window_handle) && !IsIconic(window_handle) &&
        !IsWindowFullscreen() && !IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE);
}

void resize_standalone(HWND window_handle, const s_win32_window_aspect& aspect)
{
    if (aspect.m_fit == nullptr || !standalone_windowed(window_handle))
    {
        return;
    }
    RECT client{};
    if (!GetClientRect(window_handle, &client) || client.bottom <= client.top)
    {
        return;
    }
    const auto border = nonclient_size(window_handle);
    int max_width = std::numeric_limits<int>::max() - std::max(0, border.m_width);
    int max_height = static_cast<int>(client.bottom - client.top);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromWindow(window_handle, MONITOR_DEFAULTTONEAREST), &monitor))
    {
        max_width = std::max(1, static_cast<int>(monitor.rcWork.right - monitor.rcWork.left) - border.m_width);
        max_height = std::min(max_height, std::max(1,
            static_cast<int>(monitor.rcWork.bottom - monitor.rcWork.top) - border.m_height));
    }
    const auto size = fit_aspect(aspect, max_width, max_height);
    if (size.m_width != client.right - client.left || size.m_height != client.bottom - client.top)
    {
        SetWindowPos(window_handle, nullptr, 0, 0, size.m_width + border.m_width,
            size.m_height + border.m_height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

LRESULT CALLBACK aspect_window_proc(HWND window_handle, UINT message, WPARAM wparam, LPARAM lparam)
{
    auto* aspect = static_cast<s_win32_window_aspect*>(GetPropW(window_handle, k_aspect_property));
    if (aspect == nullptr || aspect->m_previous_proc == 0)
    {
        return DefWindowProcW(window_handle, message, wparam, lparam);
    }
    const auto previous = reinterpret_cast<WNDPROC>(aspect->m_previous_proc);
    if (message == WM_SIZING && aspect->m_fit != nullptr && standalone_windowed(window_handle))
    {
        auto* rect = reinterpret_cast<RECT*>(lparam);
        const auto border = nonclient_size(window_handle);
        const int width = std::max(1, static_cast<int>(rect->right - rect->left) - border.m_width);
        const int height = std::max(1, static_cast<int>(rect->bottom - rect->top) - border.m_height);
        const int limit = std::numeric_limits<int>::max() / 2;
        const auto size = wparam == WMSZ_LEFT || wparam == WMSZ_RIGHT ?
            fit_aspect(*aspect, width, limit) :
            wparam == WMSZ_TOP || wparam == WMSZ_BOTTOM ?
                fit_aspect(*aspect, limit, height) :
                fit_aspect(*aspect, width, height);
        const int outer_width = size.m_width + border.m_width;
        const int outer_height = size.m_height + border.m_height;
        if (wparam == WMSZ_LEFT || wparam == WMSZ_TOPLEFT || wparam == WMSZ_BOTTOMLEFT)
        {
            rect->left = rect->right - outer_width;
        }
        else
        {
            rect->right = rect->left + outer_width;
        }
        if (wparam == WMSZ_TOP || wparam == WMSZ_TOPLEFT || wparam == WMSZ_TOPRIGHT)
        {
            rect->top = rect->bottom - outer_height;
        }
        else
        {
            rect->bottom = rect->top + outer_height;
        }
        return TRUE;
    }
    return CallWindowProcW(previous, window_handle, message, wparam, lparam);
}
}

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
    if (parent_handle != nullptr)
    {
        if (!sync_embedded_size())
        {
            close();
            return false;
        }
    }
    else if (m_aspect.m_fit != nullptr)
    {
        auto* window_handle = static_cast<HWND>(m_window_handle);
        if (!SetPropW(window_handle, k_aspect_property, &m_aspect))
        {
            close();
            return false;
        }
        SetLastError(ERROR_SUCCESS);
        m_aspect.m_previous_proc = SetWindowLongPtrW(window_handle, GWLP_WNDPROC,
            reinterpret_cast<LONG_PTR>(&aspect_window_proc));
        if (m_aspect.m_previous_proc == 0)
        {
            RemovePropW(window_handle, k_aspect_property);
            close();
            return false;
        }
        resize_standalone(window_handle, m_aspect);
    }
    return true;
}

void c_win32_window::close()
{
    if (m_window_handle != nullptr)
    {
        if (m_aspect.m_previous_proc != 0)
        {
            auto* window_handle = static_cast<HWND>(m_window_handle);
            SetWindowLongPtrW(window_handle, GWLP_WNDPROC, m_aspect.m_previous_proc);
            RemovePropW(window_handle, k_aspect_property);
            m_aspect.m_previous_proc = 0;
        }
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
            if (width > 0 && height > 0)
            {
                const auto size = fit_aspect(m_aspect, width, height);
                const int x = (width - size.m_width) / 2;
                const int y = (height - size.m_height) / 2;
                POINT origin{};
                if (!ClientToScreen(child_handle, &origin) ||
                    !ScreenToClient(parent_handle, &origin))
                {
                    return false;
                }
                if (size.m_width != child_rect.right - child_rect.left ||
                    size.m_height != child_rect.bottom - child_rect.top ||
                    origin.x != x || origin.y != y)
                {
                    if (!SetWindowPos(child_handle, nullptr, x, y,
                        size.m_width, size.m_height, SWP_NOZORDER | SWP_NOACTIVATE))
                    {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

void c_win32_window::set_display_aspect(int width, int height, t_window_aspect_fit fit)
{
    if (width <= 0 || height <= 0 || fit == nullptr ||
        (m_aspect.m_width == width && m_aspect.m_height == height && m_aspect.m_fit == fit))
    {
        return;
    }
    m_aspect.m_width = width;
    m_aspect.m_height = height;
    m_aspect.m_fit = fit;
    if (m_window_handle != nullptr && !embedded())
    {
        resize_standalone(static_cast<HWND>(m_window_handle), m_aspect);
    }
}

void c_win32_window::poll_events()
{
    PollInputEvents();
    if (!embedded() && IsKeyPressed(KEY_F11))
    {
        ToggleBorderlessWindowed();
        resize_standalone(static_cast<HWND>(m_window_handle), m_aspect);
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
