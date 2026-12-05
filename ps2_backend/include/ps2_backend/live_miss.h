#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Stage one guest-proven cache miss; caller holds the actual IR lock.
    // Never modifies the authoritative shared IR or publishes a response.
    t_json stage_live_miss(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& output, std::uint32_t pc);
}
