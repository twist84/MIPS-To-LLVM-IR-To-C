#pragma once

#include "native_activation_detail.h"
#include "native_patch_compilation.h"
#include "ps2_backend/process.h"

#include <chrono>

namespace ps2_backend::native_session_finalisation
{
    using native_activation_detail::s_replacement_prefix;
    using native_patch_detail::s_raw_lift_cache;

    // Caller retains both generation locks through finalisation.
    t_json finalise_session_caches_locked(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& cache, const std::filesystem::path& dest,
        unsigned profile, const t_json& session_inputs, const t_json& selection,
        bool ordinary_discovery, bool stage_validation, bool successful_stop,
        const t_json& stage_inputs, const std::filesystem::path& stage_cache,
        bool stage_cache_hit, const t_json& projected_link, const s_raw_lift_cache& raw_cache,
        bool stream_output);

    void publish_session_receipt(const std::filesystem::path& dest, const t_json& receipt,
        std::chrono::steady_clock::time_point finishing_started, bool stream_output);

    t_json validate_replacement_chain(const std::vector<s_replacement_prefix>& chain,
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools);

    t_json publish_session_append_locked(bool persist_discovery,
        const std::vector<s_replacement_prefix>& chain, const s_process_result& result,
        const t_json& stopped, const s_process_request& request,
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& cache,
        unsigned profile, const t_json& selection,
        const std::optional<s_native_replay_request>& replay,
        const std::optional<s_direct_preparation_request>& direct);
}
