#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Compare explicit historical worker delta receipts by registration slot.
    // packed_p8 adds the original experiment's five measured identity gates.
    // Neither mode authenticates a runner, inventory or matched workload.
    t_json compare_vu1_worker_profiles(const std::filesystem::path& control,
        const std::filesystem::path& expanded, bool packed_p8);
}
