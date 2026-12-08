#pragma once

#include "native_patch_compilation.h"
#include "ps2_backend/process.h"

namespace ps2_backend::native_session_patch
{
    using native_patch_detail::s_code_patch;
    using native_patch_detail::s_raw_lift_cache;

    struct s_session_patch_stage
    {
        std::filesystem::path patch_plan;
        t_json projected_link = nullptr;
        t_json stage_inputs = nullptr;
        std::filesystem::path stage_cache;
        bool stage_cache_hit = false;
        s_raw_lift_cache raw_cache;
        std::filesystem::path ram_plan;
    };

    void validate_combined_session_patch(const std::filesystem::path& executable_elf,
        const std::filesystem::path& metadata, const std::filesystem::path& dest,
        const std::optional<s_data_patch_selection>& combined_ram, const t_json& ram_patch,
        const t_json& patch, const t_json& projected_link);

    // Caller owns both generation locks and the authenticated opening selection.
    s_session_patch_stage prepare_session_patch_locked(const std::filesystem::path& elf,
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& cache,
        const std::filesystem::path& dest, unsigned profile, unsigned workers,
        std::string_view runner_sha256, bool sparse_patch, bool overlay_patch, bool full_stage,
        bool stream_output, const std::optional<s_orc_bridge>& orc_bridge,
        const std::optional<s_native_replay_plan>& replay_plan,
        const std::optional<s_data_patch_selection>& data_patch,
        const std::optional<s_data_patch_selection>& combined_ram,
        const std::optional<s_code_patch>& code, const t_json& patch, const t_json& ram_patch,
        const t_json& selection, const t_json& session_inputs, s_process_request& request);
}
