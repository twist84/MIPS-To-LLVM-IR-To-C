#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Flat, complete object inventory; no cache publication or link authority.
    t_json inspect_ir_objects(const std::filesystem::path& ir,
        const std::filesystem::path& manifest, const std::filesystem::path& elf = {},
        const std::filesystem::path& library = {});
}
