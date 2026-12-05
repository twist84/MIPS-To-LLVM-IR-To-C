#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/link_plan.h"

#include <filesystem>

namespace ps2_backend
{
    // Session-local prefix derived from validated replacements under both locks.
    struct s_live_prefix
    {
        std::filesystem::path metadata;
        t_json inputs;
        t_ir_paths paths;
    };

    t_json verify_live_prefix(const s_live_prefix& prefix, const t_json& baseline);

    // Stage one guest-proven cache miss; caller holds the actual IR lock.
    // Never modifies the authoritative shared IR or publishes a response.
    t_json stage_live_miss(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& output, std::uint32_t pc,
        const s_live_prefix* prefix = nullptr);
}
