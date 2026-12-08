#pragma once

#include "ps2_backend/direct.h"

namespace ps2_backend::direct_detail
{
    inline std::string path_text(std::filesystem::path path)
    {
        const auto value = path.make_preferred().u8string();
        return std::string(reinterpret_cast<const char*>(value.data()), value.size());
    }

    inline std::filesystem::path from_text(const std::string& value)
    {
        return std::filesystem::path(std::u8string(
            reinterpret_cast<const char8_t*>(value.data()), value.size()));
    }


    std::string_view diagnostic_leaf(std::string_view name);

    bool reserved_diagnostic(std::string_view name, const std::filesystem::path& path,
                             const std::filesystem::path& runtime);

    t_json output_identity(const std::filesystem::path& path);
}
