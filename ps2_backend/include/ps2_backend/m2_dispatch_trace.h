#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Offline host dispatch observations; not instruction or cycle evidence.
    t_json inspect_m2_dispatch_trace(const std::filesystem::path& log,
        const std::filesystem::path& report, std::uint64_t top = 12,
        std::uint64_t max_records = 200000, const std::filesystem::path& catalog = {},
        const t_json& revision = nullptr);
}
