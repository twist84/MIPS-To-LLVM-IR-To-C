#pragma once

#include <filesystem>
#include <memory>

namespace ps2_backend
{
    class c_file_lock
    {
    public:
        explicit c_file_lock(const std::filesystem::path& path);
        ~c_file_lock();
        c_file_lock(const c_file_lock&) = delete;
        c_file_lock& operator=(const c_file_lock&) = delete;

    private:
        struct s_impl;
        std::unique_ptr<s_impl> m_impl;
    };

    // Same lock pathname as tools_r5900/shared_ee_ir.py for the actual IR root.
    std::filesystem::path shared_ir_lock_path(const std::filesystem::path& metadata);
}
