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

    void validate_session_overlay(bool acknowledged, bool overlay_patch,
        const std::optional<s_orc_bridge>& orc_bridge, const t_json& projected_link,
        const std::filesystem::path& dest, const std::filesystem::path& bridge,
        const std::filesystem::path& object_cache);

    void collect_session_live_acks(bool live_groups, const std::filesystem::path& control,
        const std::filesystem::path& live_path, const std::string& group_plan_hash,
        const std::string& group_status_hash, const std::string& group_catalogue_hash,
        const t_json& live_status, t_json& live_acks, std::optional<std::uint32_t>& live_mask);

    struct s_live_patch_controls
    {
        t_json live_status = nullptr;
        t_json live_acks = t_json::array();
        std::optional<std::uint32_t> live_mask;
        std::string group_plan_hash, group_status_hash, group_catalogue_hash;
        std::filesystem::path live_path, control;
    };

    void prepare_scheduled_patch_controls(const std::filesystem::path& dest,
        const t_json& projected_link, const std::vector<std::uint32_t>& scheduled_code,
        const std::vector<std::uint32_t>& scheduled_ram, s_process_request& request);

    s_live_patch_controls prepare_live_patch_controls(bool live_groups,
        const std::filesystem::path& executable_elf, const std::filesystem::path& dest,
        const std::optional<s_code_patch>& code, const std::optional<s_data_patch_selection>& data_patch,
        const std::optional<s_data_patch_selection>& combined_ram, const t_json& projected_link,
        const std::vector<std::uint32_t>& diagnostic_masks,
        const std::optional<s_native_replay_plan>& replay_plan, s_process_request& request);
}
