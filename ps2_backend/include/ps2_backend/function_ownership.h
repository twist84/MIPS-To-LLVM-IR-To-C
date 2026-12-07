#pragma once

#include "ps2_backend/json.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <span>

namespace ps2_backend
{
    using t_pc_owners = std::map<std::uint32_t, std::set<std::uint32_t>>;

    struct s_patch_inventory
    {
        t_pc_owners words, blocks;
    };

    // Existing strict patch-owner metadata validation. Does not authenticate
    // source provenance, executable bytes or runtime admission.
    std::uint32_t patch_pc(const t_json& item);
    s_patch_inventory patch_inventory(const t_json& metadata);
    t_json inspect_function_ownership(const std::filesystem::path& metadata,
        std::span<const std::uint32_t> queries);
}
