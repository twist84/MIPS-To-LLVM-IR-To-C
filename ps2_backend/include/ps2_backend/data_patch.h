#pragma once

#include "ps2_backend/json.h"
#include <filesystem>
#include <span>
#include <vector>

namespace ps2_backend
{
    struct s_data_patch_selection
    {
        std::filesystem::path directory;
        std::string sha256;
        std::vector<std::string> groups;
    };

    // Caller holds the authenticated original-generation lock.
    // Returns exact runner plan bytes and source/selection identity.
    t_json prepare_data_patch(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_data_patch_selection& selection);
}
