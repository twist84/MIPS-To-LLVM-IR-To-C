#pragma once

#include "ps2_backend/layout.h"
#include "ps2_backend/projection.h"

namespace ps2_backend
{
    struct s_catalogue
    {
        s_elf_identity identity;
        std::filesystem::path path;
        s_patch_file patch;
        std::vector<std::string> kinds;
    };

    struct s_selection_preview
    {
        std::vector<std::string> groups;
        std::optional<std::string> aspect;
    };

    std::optional<s_catalogue> inspect_catalogue(const std::filesystem::path& elf,
                                                 const std::filesystem::path& directory);
    std::vector<std::string> incompatible_video_groups(std::string_view name);
    s_selection_preview preview_selection(const s_catalogue& catalogue, std::span<const std::string> names);
    std::string catalogue_json(const s_catalogue& catalogue);
    std::string preview_json(const s_selection_preview& preview);
}
