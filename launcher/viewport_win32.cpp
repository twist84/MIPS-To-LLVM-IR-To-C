#include "viewport_win32.h"
#include "process_win32.h"

#include <windows.h>

#include <algorithm>

namespace launcher
{
    namespace
    {
        constexpr wchar_t embed_property[] = L"MipsEmbeddedViewport";
        constexpr wchar_t fullscreen_request[] = L"MipsFullscreenRequest";
        constexpr wchar_t fullscreen_ack[] = L"MipsFullscreenAck";
        constexpr wchar_t viewport_class[] = L"MipsLauncherViewport";

        LRESULT CALLBACK viewport_proc(HWND window_handle, UINT message, WPARAM wparam, LPARAM lparam)
        {
            return DefWindowProcW(window_handle, message, wparam, lparam);
        }

        bool register_viewport_class()
        {
            WNDCLASSW window_class{};
            window_class.lpfnWndProc = viewport_proc;
            window_class.hInstance = GetModuleHandleW(nullptr);
            window_class.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            window_class.lpszClassName = viewport_class;
            return RegisterClassW(&window_class) != 0 ||
                   GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }
    }

    c_viewport::c_viewport(void* root_handle) : m_root_handle(root_handle)
    {
        const auto root = static_cast<HWND>(root_handle);
        if (!IsWindow(root) || !register_viewport_class())
        {
            return;
        }
        SetWindowLongPtrW(root, GWL_STYLE, GetWindowLongPtrW(root, GWL_STYLE) | WS_CLIPCHILDREN);
        m_host_handle = CreateWindowExW(0, viewport_class, L"",
            WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            0, 0, 1, 1, root, nullptr, GetModuleHandleW(nullptr), nullptr);
    }

    c_viewport::~c_viewport()
    {
        if (m_host_handle && IsWindow(static_cast<HWND>(m_host_handle)))
        {
            DestroyWindow(static_cast<HWND>(m_host_handle));
        }
    }

    bool c_viewport::ready() const
    {
        return m_host_handle != nullptr && IsWindow(static_cast<HWND>(m_host_handle));
    }

    std::string c_viewport::handle_string() const
    {
        return std::to_string(reinterpret_cast<std::uintptr_t>(m_host_handle));
    }

    bool c_viewport::layout(int x, int y, int width, int height, int screen_width, int screen_height,
                            bool visible)
    {
        if (!ready())
        {
            return false;
        }
        const auto host = static_cast<HWND>(m_host_handle);
        RECT client{};
        if (!GetClientRect(static_cast<HWND>(m_root_handle), &client) ||
            screen_width <= 0 || screen_height <= 0 ||
            client.right <= client.left || client.bottom <= client.top)
        {
            return false;
        }
        const int cw = static_cast<int>(client.right - client.left);
        const int ch = static_cast<int>(client.bottom - client.top);
        x = MulDiv(x, cw, screen_width);
        y = MulDiv(y, ch, screen_height);
        width = std::max(1, MulDiv(width, cw, screen_width));
        height = std::max(1, MulDiv(height, ch, screen_height));
        if (x != m_x || y != m_y || width != m_width || height != m_height || visible != m_visible)
        {
            // Do not send geometry/visibility changes on every frame. The
            // renderer owns its cross-process child; never resize it here.
            const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS |
                               (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW);
            if (!SetWindowPos(host, nullptr, x, y, width, height, flags))
            {
                return false;
            }
            m_x = x;
            m_y = y;
            m_width = width;
            m_height = height;
            m_visible = visible;
        }
        return true;
    }

    void* c_viewport::child(const c_process& process)
    {
        if (!ready() || !process.active())
        {
            m_child_handle = nullptr;
            return nullptr;
        }
        const auto valid = [&](HWND handle)
        {
            return IsWindow(handle) &&
                GetPropW(handle, embed_property) == m_host_handle && process.owns_window(handle);
        };
        if (m_child_handle && valid(static_cast<HWND>(m_child_handle)))
        {
            return m_child_handle;
        }
        m_child_handle = nullptr;
        // Only accept the renderer belonging to this launcher job and its
        // exact viewport mailbox, not an unrelated similarly named window.
        HWND handle = nullptr;
        while ((handle = FindWindowExW(static_cast<HWND>(m_host_handle), handle, nullptr,
                                      L"PlayStation 2 - native WebGPU")) != nullptr)
        {
            if (valid(handle))
            {
                m_child_handle = handle;
                break;
            }
        }
        return m_child_handle;
    }

    bool c_viewport::request_close(const c_process& process)
    {
        const auto handle = static_cast<HWND>(child(process));
        return handle && PostMessageW(handle, WM_CLOSE, 0, 0) != FALSE;
    }

    bool c_viewport::request_fullscreen(const c_process& process)
    {
        const auto handle = static_cast<HWND>(child(process));
        if (!handle || m_pending)
        {
            return false;
        }
        const auto request = (++m_sequence << 3u) | (m_fullscreen ? 1u : 2u);
        if (!SetPropW(handle, fullscreen_request, reinterpret_cast<HANDLE>(request)))
        {
            return false;
        }
        m_pending = request;
        return true;
    }

    void c_viewport::update(const c_process& process, std::string& status)
    {
        const auto handle = static_cast<HWND>(child(process));
        if (!handle)
        {
            m_pending = 0;
            m_fullscreen = false;
            m_key_down = false;
            return;
        }
        if (m_pending)
        {
            const auto ack = reinterpret_cast<std::uintptr_t>(GetPropW(handle, fullscreen_ack));
            if (ack == m_pending || ack == (m_pending | 4u))
            {
                if (ack == m_pending)
                {
                    m_fullscreen = (m_pending & 3u) == 2u;
                    status = m_fullscreen ? "Game fullscreen." : "Game embedded.";
                }
                else
                {
                    status = "Native fullscreen transition refused.";
                }
                m_pending = 0;
            }
        }
        const HWND foreground = GetForegroundWindow();
        const HWND root = foreground ? GetAncestor(foreground, GA_ROOT) : nullptr;
        const bool focused = root == m_root_handle || root == handle;
        const bool down = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
        if (focused && down && !m_key_down)
        {
            request_fullscreen(process);
        }
        m_key_down = down;
    }

    void c_viewport::reset()
    {
        m_child_handle = nullptr;
        m_sequence = 0;
        m_pending = 0;
        m_fullscreen = false;
        m_key_down = false;
    }

    bool c_viewport::connected() const
    {
        return m_child_handle != nullptr;
    }

    bool c_viewport::fullscreen() const
    {
        return m_fullscreen;
    }
}
