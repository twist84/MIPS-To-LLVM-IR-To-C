#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Offline comparison of stopped retail replay evidence. This proves
    // matching retained workload evidence only; not process provenance,
    // actual instrumentation, compiler identity or profile qualification.
    t_json compare_ee_ir_training_replays(const t_json& profile_receipt,
        const std::filesystem::path& reference, const std::filesystem::path& training);
}
