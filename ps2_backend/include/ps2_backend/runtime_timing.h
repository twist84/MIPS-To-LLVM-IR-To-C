#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Read-only historical timing evidence. Window boundaries are sampled,
    // not interpolated or exact dispatch-level measurements.
    t_json inspect_runtime_timing(const std::filesystem::path& report,
        const std::filesystem::path& provenance, const std::filesystem::path& log,
        std::uint64_t first_dispatch = 35000000, std::uint64_t last_dispatch = 39500000);
}
