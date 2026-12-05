#pragma once

#include <cstdint>

namespace mips
{
struct s_win32_window_surface
{
    void* m_window_handle;
    void* m_instance_handle;
    int m_width;
    int m_height;
};

struct s_framebuffer_size
{
    int m_width;
    int m_height;
};

// The caller supplies the same fitting calculation used by its renderer.
using t_window_aspect_fit = s_framebuffer_size (*)(int, int, int, int);

struct s_win32_window_aspect
{
    int m_width = 0;
    int m_height = 0;
    t_window_aspect_fit m_fit = nullptr;
    std::intptr_t m_previous_proc = 0;
};

class c_win32_window final
{
public:
    c_win32_window() = default;
    ~c_win32_window();
    c_win32_window(const c_win32_window&) = delete;
    c_win32_window& operator=(const c_win32_window&) = delete;

    bool open(int width, int height, const char* title, const char* parent_handle);
    void close();
    bool sync_embedded_size();
    void set_display_aspect(int width, int height, t_window_aspect_fit fit);
    void poll_events();
    bool should_close() const;
    bool embedded() const { return m_parent_window_handle != nullptr; }
    s_win32_window_surface surface() const;
    s_framebuffer_size framebuffer_size() const;

private:
    bool set_detached_fullscreen(bool enabled);
    void poll_fullscreen_request();

    s_win32_window_aspect m_aspect{};
    std::intptr_t m_embedded_style = 0;
    std::uintptr_t m_fullscreen_request = 0;
    bool m_detached_fullscreen = false;
    void* m_parent_window_handle = nullptr;
    void* m_window_handle = nullptr;
};
}
