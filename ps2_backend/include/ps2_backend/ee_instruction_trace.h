#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <string_view>

namespace ps2_backend
{
    // Cycle-neutral instruction order validation. Reference provenance is
    // supplied by the caller and is not independently authenticated.
    t_json inspect_ee_instruction_trace(const std::filesystem::path& native,
        const std::filesystem::path& report = {}, std::string_view loop = "-",
        const std::filesystem::path& reference = {}, std::string_view provenance = {});
}
