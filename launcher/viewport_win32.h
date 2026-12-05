#pragma once

#include <cstdint>
#include <string>

namespace launcher
{
    class c_process;

    class c_viewport
    {
    public:
        explicit c_viewport(void* root_handle);
        ~c_viewport();
        c_viewport(const c_viewport&) = delete;
        c_viewport& operator=(const c_viewport&) = delete;

        bool ready() const;
        std::string handle_string() const;
        void layout(int x, int y, int width, int height, int screen_width, int screen_height, bool visible);
        void update(const c_process& process, std::string& status);
        bool request_close(const c_process& process);
        bool request_fullscreen(const c_process& process);
        void reset();
        bool connected() const;
        bool fullscreen() const;

    private:
        void* child(const c_process& process);

        void* m_root_handle{};
        void* m_host_handle{};
        void* m_child_handle{};
        std::uintptr_t m_sequence{};
        std::uintptr_t m_pending{};
        bool m_fullscreen{};
        bool m_key_down{};
        bool m_visible{};
        int m_x{-1}, m_y{-1}, m_width{-1}, m_height{-1};
    };
}
