#pragma once

#include "ps2_backend/layout.h"
#include "ps2_backend/options.h"
#include "ps2_backend/json.h"
#include "ps2_backend/data_patch.h"

#include <optional>

namespace ps2_backend
{
    // Shared current-user expansion and presentation validation for replay and
    // caller-selected Direct runner sessions.
    std::filesystem::path expand_current_user_path(std::string_view raw);
    void validate_presentation_options(std::string_view aspect, std::string_view scale,
                                       std::string_view texture_upscale, std::string_view deinterlace);
    std::string presentation_input_path(const std::filesystem::path& root,
                                        const std::filesystem::path& path, bool card);

    struct s_session_request
    {
        std::filesystem::path workspace, disc, bridge;
        std::string speed = "100";
        std::optional<std::uint64_t> parent_hwnd;
        t_options runtime;
    };

    struct s_unpatched_plan
    {
        s_session_options session;
        std::vector<std::filesystem::path> output_directories;
    };

    // Read-only planning. The execution layer must revalidate before launch,
    // clear inherited runtime variables, and prepare the listed directories.
    s_unpatched_plan plan_unpatched_session(const s_session_request& request);
    std::string unpatched_plan_json(const s_unpatched_plan& plan);

    // Typed outer settings for native Full replay, using the existing
    // runtime option vocabulary. No arbitrary runner argv or environment.
    struct s_native_patch_request
    {
        std::filesystem::path directory, bridge;
        std::string catalogue_key, mode, bridge_sha256;
        std::vector<std::string> groups;
        bool live{}, prepare_missing{};
    };

    struct s_native_patch_plan
    {
        s_data_patch_selection primary;
        std::optional<s_data_patch_selection> ram;
        std::filesystem::path bridge;
        std::string bridge_sha256, catalogue_key, mode;
        bool executable{}, overlay{}, live{}, prepare_missing{};
        std::vector<std::uint32_t> code_toggle_fields, ram_toggle_fields;
        bool operator==(const s_native_patch_plan&) const = default;
    };

    struct s_p40_options
    {
        std::uint32_t max_dispatches = 40000000u;
        bool listen{}, headless{}, sync_vu1{}, sync_gs{}, runtime_profile{}, hotspots{}, boundary_timing{}, overlap_profile{};
        std::optional<bool> host_audio;
        std::optional<std::uint64_t> fixed_rtc_utc;
        std::optional<std::uint32_t> deterministic_batch_limit;
        bool require_native_vu1{}, observation_join{}, worker_profile{}, join_profile{}, gs_packed_direct{};
        std::string vu1_aot = "auto";
        std::filesystem::path vu1_static_manifest;
        std::optional<std::uint32_t> vu1_register_pilots;
    };

    struct s_native_replay_request
    {
        s_session_request session;
        std::string aspect = "4:3", scale = "1", texture_upscale = "0", deinterlace = "0";
        std::filesystem::path aspect_file, deinterlace_file, memcard, orc_bridge;
        std::string orc_bridge_sha256;
        bool discard_card_writes = false;
        std::optional<s_native_patch_request> patch;
        std::optional<s_p40_options> p40;
    };

    struct s_native_replay_plan
    {
        std::filesystem::path disc, elf, orc_bridge, iop_build_out, vu1_static_manifest;
        std::string orc_bridge_sha256, vu1_static_receipt_sha256;
        std::optional<std::uint32_t> vu1_register_pilots;
        std::vector<std::string> arguments;
        t_options environment;
        std::vector<std::filesystem::path> output_directories;
        std::uint32_t max_dispatches{}, timeout_ms{};
        bool quick_probe{}, automatic_pending{}, matched{}, recover{};
        unsigned probe_miss_limit{}, probe_passes{};
        std::optional<s_native_patch_plan> patch;
        bool operator==(const s_native_replay_plan&) const = default;
    };

    s_native_replay_request read_native_replay_request(const std::filesystem::path& workspace,
        const std::filesystem::path& disc, const t_json& settings);
    s_native_replay_plan plan_native_replay(const s_native_replay_request& request,
        const std::filesystem::path& session);
    t_json native_replay_plan_json(const s_native_replay_plan& plan);
}
