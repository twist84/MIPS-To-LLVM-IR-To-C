#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace ps2_backend::backend_detail
{
    // Decode exact UTF-8 bytes without imposing a caller admission policy.
    // Empty-path and embedded-NUL checks belong to the calling protocol.
    inline std::filesystem::path path_from_utf8(std::string_view text)
    {
        return std::filesystem::path(std::u8string(
            reinterpret_cast<const char8_t*>(text.data()), text.size()));
    }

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
