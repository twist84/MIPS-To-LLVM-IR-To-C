#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Historical inclusive native boundary profile; metadata owners are
    // lookup candidates, not authenticated runtime dispatch ownership.
    t_json inspect_ee_pc_profile(const std::filesystem::path& csv,
        const std::filesystem::path& log, const std::filesystem::path& metadata,
        bool nested_enabled, std::uint64_t first = 35000000, std::uint64_t last = 39500000);
}
