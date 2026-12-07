#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/link_plan.h"

#include <filesystem>
#include <span>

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

    struct s_known_ir_manifest
    {
        std::filesystem::path path;
        std::string sha256;
        std::size_t entries{};
    };

    // Select compatible canonical/legacy profile and history inventories.
    // Existing-map repair additionally filters by the authenticated prior map.
    s_known_ir_manifest select_known_ir_manifest(const std::filesystem::path& elf,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& canonical_manifest,
        const std::filesystem::path& history, const t_json* expected = nullptr);

    // Strict, isolated known-entry reconstruction; no guest execution or activation.
    t_json reconstruct_known_ir(const std::filesystem::path& elf,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& manifest,
        std::string_view manifest_sha256, const std::filesystem::path& output,
        std::uint32_t timeout_ms);

    // Reconstruct from an explicitly selected legacy receipt in an unpacked
    // verified backup. The independently supplied digest binds the backup
    // inventory. No cached native objects, publication or guest execution.
    t_json reconstruct_ir_backup(const std::filesystem::path& elf,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& backup,
        std::string_view inventory_sha256, std::string_view manifest_name,
        const std::filesystem::path& output, std::uint32_t timeout_ms);

    // Stage a guest-proven cache miss and optional bounded table siblings;
    // the caller holds the actual IR lock. The first entry is mandatory.
    // Never modifies the authoritative shared IR or publishes a response.
    t_json stage_live_miss(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& output, std::uint32_t pc,
        const s_live_prefix* prefix = nullptr,
        std::span<const std::uint32_t> siblings = {});
}
