#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/link_plan.h"
#include "ps2_backend/data_patch.h"
#include "ps2_backend/session.h"
#include "ps2_backend/direct.h"

#include <filesystem>
#include <cstdint>
#include <optional>
#include <set>

namespace ps2_backend
{
    // Read-only LLVM SDK parse/verification for a .ll file or flat directory.
    // No object emission, cache publication or guest admission.
    t_json verify_native_ir(const std::filesystem::path& input);

    // Exact LLVM SDK identity, separate from the historical llvmlite emitter.
    t_json native_target_identity();

    // Extract the complete nonzero entry-switch cases from exact,
    // digest-bound ordinary EE IR. Does not authorize guest admission.
    std::set<std::uint32_t> ordinary_ir_dispatch_cases(const std::filesystem::path& module,
        std::string_view expected_sha256, std::string_view symbol, std::uint32_t entry);
    // Compile a verified module into a fresh isolated directory. Never
    // publish objects.json or overwrite an existing native cache.
    struct s_previous_batch
    {
        std::filesystem::path directory;
        std::string receipt_sha256;
    };

    // The manifest lists the entire desired module inventory. Reuse is
    // confined to an independently identified, immutable previous receipt.
    t_json emit_native_batch(const std::filesystem::path& manifest,
        const std::filesystem::path& output, const std::filesystem::path& emitter,
        unsigned profile, unsigned workers, const std::optional<s_previous_batch>& previous = {});

    // Run the experimental data-dispatch link in an exclusively reserved
    // directory. The receipt is not a production runtime admission record.
    t_json execute_data_link(const std::filesystem::path& metadata,
        const std::filesystem::path& batch, std::string_view receipt_sha256,
        const std::filesystem::path& source, const std::filesystem::path& compiler,
        const std::filesystem::path& directory,
        const std::optional<s_previous_batch>& previous = {}, const t_ir_paths& ir_paths = {});

    // Prepare a source-bound, isolated native generation. No active pointer
    // or legacy cache is modified; the caller owns the shared IR lock.
    t_json prepare_native_generation(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& output, unsigned profile, unsigned workers);

    // Select or validate the separate native active pointer; not runtime admission.
    // Candidate.directory is a direct generation basename within the cache.
    t_json select_native_generation(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile,
        const std::optional<s_previous_batch>& candidate = {});

    // Prepare a cold canonical game or authenticate an existing warm one.
    // Does not launch the runner or replace stale or unidentified IR.
    // Combined Full replay may defer warm admission; its pending receipt
    // has no selection or launch authority until run_active_generation.
    t_json prepare_disc_generation(const std::filesystem::path& workspace,
        const std::filesystem::path& disc, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        unsigned profile, unsigned workers, std::uint32_t timeout_ms, bool stream_output = false,
        bool existing_only = false, bool recover_native = false,
        bool force_relink = false, bool reuse_only = false,
        bool defer_warm_replay = false);

    struct s_orc_bridge
    {
        std::filesystem::path library;
        std::string sha256;
    };

    // Bounded headless execution under both generation locks.
    t_json run_active_generation(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile,
        const std::filesystem::path& runner, std::string_view runner_sha256,
        const std::filesystem::path& session, std::uint32_t max_dispatches, std::uint32_t timeout_ms,
        unsigned miss_budget = 0, unsigned workers = 1, bool persist_discovery = false,
        const std::optional<s_data_patch_selection>& data_patch = {}, bool executable_patch = false,
        const std::optional<s_data_patch_selection>& combined_ram = {}, bool sparse_patch = false, bool overlay_patch = false,
        const std::optional<s_orc_bridge>& orc_bridge = {}, bool live_groups = false,
        const std::vector<std::uint32_t>& diagnostic_masks = {},
        const std::optional<s_native_replay_request>& replay = {}, bool stream_output = false,
        const std::optional<t_json>& expected_selection = {},
        const std::optional<s_direct_preparation_request>& direct = {},
        t_json* deferred_preparation = nullptr);

    // Canonical full-discovery Game runner pilot; authenticates preparation,
    // executes under the same generation locks and retains session evidence.
    t_json run_direct_preparation(const s_direct_preparation_request& request,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& runner,
        std::string_view runner_sha256, const std::filesystem::path& session,
        bool stream_output);

    // Link a staged, append-only miss against the authenticated active batch.
    // The result is immutable and session-local, never an active generation.
    t_json link_staged_miss(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& cache, unsigned profile, const std::filesystem::path& stage,
        std::string_view stage_sha256, const std::filesystem::path& output, unsigned workers);

    t_json emit_native_module(const std::filesystem::path& input,
                              const std::filesystem::path& output, unsigned profile);
}
