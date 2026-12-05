#pragma once

#include "window_settings.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace launcher
{
    unsigned long process_id();
    void size_default_window(void* window_handle, float dpi_scale);
    std::optional<s_window_placement> get_window_placement(void* window_handle);
    bool restore_window_placement(void* window_handle, const s_window_placement& saved);
    std::optional<std::string> browse_path(void* parent_handle, bool directory,
                                           const std::string& initial, bool output = false);
    bool replace_file(const std::filesystem::path& temporary,
                      const std::filesystem::path& destination);
    std::filesystem::path windows_fonts_directory();

    class c_process
    {
    public:
        c_process() = default;
        ~c_process();
        c_process(const c_process&) = delete;
        c_process& operator=(const c_process&) = delete;

        bool start(const std::vector<std::string>& args, const std::filesystem::path& log,
                   std::string& error);
        bool active() const;
        bool owns_window(void* window_handle) const;
        std::optional<unsigned long> poll();
        void terminate();

    private:
        void reset();
        void* m_process_handle{};
        void* m_job_handle{};
    };
}
