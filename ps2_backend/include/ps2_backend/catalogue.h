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

    struct s_mixed_partition
    {
        s_patch_file executable;
        std::vector<s_patch_write> ram;
        std::vector<std::string> mixed;
    };

    s_mixed_partition partition_mixed_selection(std::span<const std::uint8_t> data,
        const s_patch_file& patch, std::span<const std::string> executable_groups,
        std::span<const std::string> data_groups);
    std::string partition_json(const s_mixed_partition& partition);

    std::optional<s_catalogue> inspect_catalogue(const std::filesystem::path& elf,
                                                 const std::filesystem::path& directory);
    std::vector<std::string> incompatible_video_groups(std::string_view name);
    s_selection_preview preview_selection(const s_catalogue& catalogue, std::span<const std::string> names);
    std::string catalogue_json(const s_catalogue& catalogue);
    // Existing raylib launcher transport, without Python or runtime admission.
    std::string catalogue_transport(const s_catalogue& catalogue);
    std::string preview_json(const s_selection_preview& preview);
}
