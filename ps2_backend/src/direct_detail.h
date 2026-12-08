#pragma once

#include "ps2_backend/direct.h"

#include <span>

namespace ps2_backend::direct_detail
{
    struct s_descriptor
    {
        std::string_view name, kind, initial, help, choices;
    };

    struct s_direct_option
    {
        std::string_view group;
        const s_descriptor* descriptor;
    };

    inline constexpr std::string_view tools[]{"Boot session", "Game runner (Python)", "Native runner"};

    std::span<const s_direct_option> options_for(std::string_view tool);

    std::vector<std::string> lines(std::string_view text);
    std::string packed_field(std::string_view text);
    void validate_argument(std::string_view text);
    std::string transport(std::span<const std::string> arguments);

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
