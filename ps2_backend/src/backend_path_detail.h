#pragma once

#include <filesystem>
#include <string>
#include <utility>

namespace ps2_backend::backend_detail
{
    // These spellings are intentionally distinct: receipt identity can
    // depend on the exact separator representation.
    inline std::string native_path_utf8(const std::filesystem::path& path)
    {
        const auto value = path.u8string();
        return std::string(reinterpret_cast<const char*>(value.data()), value.size());
    }

    inline std::string generic_path_utf8(const std::filesystem::path& path)
    {
        const auto value = path.generic_u8string();
        return std::string(reinterpret_cast<const char*>(value.data()), value.size());
    }

    inline std::string preferred_path_utf8(std::filesystem::path path)
    {
        const auto value = path.make_preferred().u8string();
        return std::string(reinterpret_cast<const char*>(value.data()), value.size());
    }
}
