#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/discovery_evidence.h"
#include "ps2_backend/inventory.h"

#include <cstddef>
#include <filesystem>

namespace ps2_backend
{
    inline constexpr std::size_t max_ir_rank = 1000;
    // Refresh module rankings after optional object accounting enriches the rows.
    void rank_ir_modules(t_json& report, std::size_t top);

    // Read-only coverage comparison of one quiescent, flat IR directory.
    // Caller must authenticate the logical inventory before/after scanning.
    t_json inspect_ir_paths(const t_module_paths& paths, const s_discovery_inputs* discovery = nullptr, std::size_t top = 0);
    t_json inspect_ir_overlap(const std::filesystem::path& directory, const s_discovery_inputs* discovery = nullptr, std::size_t top = 0);
}
