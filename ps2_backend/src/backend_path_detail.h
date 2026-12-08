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
        // Construct char8_t objects rather than reading char storage through
        // a char8_t pointer. Preserve all input bytes, including zero.
        std::u8string value;
        value.reserve(text.size());
        for (unsigned char ch : text)
        {
            value.push_back(static_cast<char8_t>(ch));
        }
        return std::filesystem::path(value);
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
