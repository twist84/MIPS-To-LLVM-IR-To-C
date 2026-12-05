#include "live_resize_win32.h"

#include <windows.h>
#include <commctrl.h>

namespace launcher
{
    struct c_live_resize::s_state
    {
        HWND m_window_handle{};
        t_repaint m_repaint{};
        void* m_context{};
        bool m_installed{};
        bool m_polling{};
        bool m_modal{};
        bool m_repainting{};

        static LRESULT CALLBACK window_proc(HWND window_handle, UINT message,
                                            WPARAM wparam, LPARAM lparam,
                                            UINT_PTR subclass_id, DWORD_PTR reference)
        {
            auto& state = *reinterpret_cast<s_state*>(reference);
            if (message == WM_ENTERSIZEMOVE)
            {
                state.m_modal = true;
            }
            // GLFW must update the screen dimensions, viewport and
            // projection before the launcher draws at the new size.
            const LRESULT result = DefSubclassProc(window_handle, message, wparam, lparam);
            if (state.m_polling && !state.m_repainting && !IsIconic(window_handle) &&
                (message == WM_SIZE || message == WM_EXITSIZEMOVE ||
                 (message == WM_PAINT && state.m_modal)))
            {
                state.m_repainting = true;
                state.m_repaint(state.m_context);
                state.m_repainting = false;
            }
            if (message == WM_EXITSIZEMOVE)
            {
                state.m_modal = false;
            }
            if (message == WM_NCDESTROY)
            {
                RemoveWindowSubclass(window_handle, window_proc, subclass_id);
                state.m_installed = false;
                state.m_window_handle = nullptr;
            }
            return result;
        }
    };

    c_live_resize::c_live_resize(void* window_handle, t_repaint repaint, void* context)
        : m_state(std::make_unique<s_state>())
    {
        m_state->m_window_handle = static_cast<HWND>(window_handle);
        m_state->m_repaint = repaint;
        m_state->m_context = context;
        if (IsWindow(m_state->m_window_handle) && repaint)
        {
            m_state->m_installed = SetWindowSubclass(m_state->m_window_handle,
                s_state::window_proc, 1, reinterpret_cast<DWORD_PTR>(m_state.get())) != FALSE;
        }
    }

    c_live_resize::~c_live_resize()
    {
        if (m_state->m_installed)
        {
            RemoveWindowSubclass(m_state->m_window_handle, s_state::window_proc, 1);
        }
    }

    void c_live_resize::set_polling(bool polling)
    {
        m_state->m_polling = polling;
    }

    bool c_live_resize::ready() const
    {
        return m_state->m_installed;
    }
}
