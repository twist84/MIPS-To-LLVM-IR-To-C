#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace launcher
{
    unsigned long process_id();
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
        std::optional<unsigned long> poll();
        void terminate();

    private:
        void reset();
        void* m_process_handle{};
        void* m_job_handle{};
    };
}
