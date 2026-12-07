#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/discovery_evidence.h"

#include <filesystem>

namespace ps2_backend
{
    // Read-only coverage comparison of one quiescent, flat IR directory.
    t_json inspect_ir_overlap(const std::filesystem::path& directory, const s_discovery_inputs* discovery = nullptr);
}
