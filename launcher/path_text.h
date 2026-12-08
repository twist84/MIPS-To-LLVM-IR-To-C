#pragma once

#include <filesystem>
#include <string>

namespace launcher
{
    inline std::string native_path_utf8(const std::filesystem::path& path)
    {
        const auto value = path.u8string();
        return std::string(value.begin(), value.end());
    }
}
