#pragma once

#include "native_patch_detail.h"

namespace ps2_backend::native_session_admission
{
    using native_patch_detail::s_code_patch;

    struct s_session_admission_paths
    {
        std::filesystem::path bridge;
        std::filesystem::path executable;
        std::filesystem::path dest;
        bool mixed{};
    };

    s_session_admission_paths validate_session_request(
        const std::filesystem::path& runner, std::string_view runner_sha256,
        const std::filesystem::path& session, std::uint32_t max_dispatches, std::uint32_t timeout_ms,
        unsigned miss_budget, unsigned workers, bool persist_discovery,
        const std::optional<s_data_patch_selection>& data_patch, bool executable_patch,
        const std::optional<s_data_patch_selection>& combined_ram, bool sparse_patch, bool overlay_patch,
        const std::optional<s_orc_bridge>& orc_bridge, bool live_groups,
        const std::vector<std::uint32_t>& diagnostic_masks,
        const std::optional<s_native_replay_request>& replay, bool stream_output,
        const std::optional<t_json>& expected_selection,
        const std::optional<s_direct_preparation_request>& direct,
        const t_json* deferred_preparation);


    struct s_session_admission_plans
    {
        std::optional<t_json> direct_plan;
        std::optional<s_native_replay_plan> replay_plan;
    };

    s_session_admission_plans validate_session_plans(
        const std::optional<s_direct_preparation_request>& direct,
        const std::optional<s_native_replay_request>& replay, const std::filesystem::path& dest,
        const std::filesystem::path& executable_elf, unsigned profile, unsigned workers,
        std::uint32_t max_dispatches, std::uint32_t timeout_ms, unsigned miss_budget,
        bool persist_discovery, const std::optional<t_json>& expected_selection,
        const std::optional<s_data_patch_selection>& data_patch,
        const std::optional<s_data_patch_selection>& combined_ram,
        bool executable_patch, bool sparse_patch, bool overlay_patch, bool live_groups,
        const std::optional<s_orc_bridge>& orc_bridge, const std::filesystem::path& bridge);


    struct s_session_patch_selection
    {
        t_json ram_patch;
        std::optional<s_code_patch> code;
        std::vector<std::uint32_t> scheduled_code;
        std::vector<std::uint32_t> scheduled_ram;
        t_json patch;
    };

    s_session_patch_selection validate_session_patch_selection(
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& tools, const std::optional<s_data_patch_selection>& data_patch,
        const std::optional<s_data_patch_selection>& combined_ram,
        const std::optional<s_native_replay_plan>& replay_plan,
        const std::optional<s_orc_bridge>& orc_bridge, bool executable_patch,
        bool sparse_patch, bool overlay_patch, bool mixed, bool live_groups, unsigned miss_budget);
}
