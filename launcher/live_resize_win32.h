#pragma once

#include <memory>

namespace launcher
{
    // Repaint on the UI thread during the Win32 modal move/resize loop.
    // The callback must never poll events or process interactive controls.
    class c_live_resize
    {
    public:
        using t_repaint = void (*)(void*);
        c_live_resize(void* window_handle, t_repaint repaint, void* context);
        ~c_live_resize();
        c_live_resize(const c_live_resize&) = delete;
        c_live_resize& operator=(const c_live_resize&) = delete;
        void set_polling(bool polling);
        bool ready() const;

    private:
        struct s_state;
        std::unique_ptr<s_state> m_state;
    };
}
