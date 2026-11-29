#pragma once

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
    void poll_events();
    bool should_close() const;
    bool embedded() const { return m_parent_window_handle != nullptr; }
    s_win32_window_surface surface() const;
    s_framebuffer_size framebuffer_size() const;

private:
    void* m_parent_window_handle = nullptr;
    void* m_window_handle = nullptr;
};
}
