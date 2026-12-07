#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/discovery_evidence.h"

#include <cstddef>
#include <filesystem>

namespace ps2_backend
{
    // Flat or matched content-addressed inventory; no cache publication or link authority.
    t_json inspect_ir_objects(const std::filesystem::path& ir,
        const std::filesystem::path& manifest, const std::filesystem::path& elf = {},
        const std::filesystem::path& library = {}, const s_discovery_inputs* discovery = nullptr, std::size_t top = 0);
}
