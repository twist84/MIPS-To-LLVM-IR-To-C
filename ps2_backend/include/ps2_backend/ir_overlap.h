#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/discovery_evidence.h"
#include "ps2_backend/inventory.h"

#include <filesystem>

namespace ps2_backend
{
    // Read-only coverage comparison of one quiescent, flat IR directory.
    // Caller must authenticate the logical inventory before/after scanning.
    t_json inspect_ir_paths(const t_module_paths& paths, const s_discovery_inputs* discovery = nullptr);
    t_json inspect_ir_overlap(const std::filesystem::path& directory, const s_discovery_inputs* discovery = nullptr);
}
