#pragma once

#include "native_activation_detail.h"
#include "native_patch_detail.h"
#include "ps2_backend/sibling_tables.h"

namespace ps2_backend::native_session_discovery
{
    using native_activation_detail::s_replacement_prefix;
    using native_patch_detail::s_code_patch;

    struct s_cache_miss_request
    {
        std::string address;
        std::uint32_t pc;
        std::string sha256;
    };

    struct s_ordinary_artifact_guards
    {
        std::vector<std::unique_ptr<c_authenticated_file>> artifacts;
        std::size_t guarded = 0;
    };

    struct s_ordinary_ownership
    {
        std::set<std::uint32_t> reserved, blocks;
    };

    struct s_ordinary_journal
    {
        t_json current = nullptr;
        t_json original = nullptr;
        std::map<std::uint32_t, t_json> entries;
    };

    struct s_aot_miss_response
    {
        std::string response;
        unsigned added;
    };

    // Callers retain both generation locks and the session-owned artifact guards.
    std::uint32_t validate_session_discovery_record(const t_json& record,
        const std::vector<std::uint8_t>& original_image, const s_elf_mapping& original_mapping);

    t_json read_discovery_journal(const std::filesystem::path& discovery_journal);

    std::optional<s_cache_miss_request> read_cache_miss_request(
        const std::filesystem::path& request_path, unsigned sequence);

    void publish_cache_miss_response(const std::filesystem::path& protocol,
        const std::string& suffix, unsigned sequence, const std::string& response,
        const std::filesystem::path& request_path, const std::string& request_hash,
        bool stream_output);

    void publish_discovery_journal(const std::filesystem::path& cache,
        const std::filesystem::path& discovery_journal,
        const std::map<std::uint32_t, t_json>& journal_entries,
        t_json& journal, t_json& original_journal);

    std::filesystem::path ordinary_lift_location(const std::filesystem::path& ordinary_lift_root,
        const t_json& journal, const t_json& session_inputs, const t_json& record);

    bool ordinary_lift_exists(const std::filesystem::path& path);

    void publish_retained_ordinary_lift(const std::filesystem::path& ordinary_lift_root,
        const t_json& journal, const t_json& session_inputs,
        const std::filesystem::path& pending_folder, const t_json& pending);

    s_ordinary_artifact_guards guard_ordinary_discovery(bool ordinary_discovery,
        const std::filesystem::path& executable_elf, std::string_view elf_hash,
        const std::filesystem::path& executable, std::string_view runner_sha256,
        const std::filesystem::path& library, const t_json& selection,
        const std::filesystem::path& effective_bridge, std::string_view effective_bridge_hash,
        const std::filesystem::path& recompiler, const t_json& session_inputs, bool stream_output);

    s_ordinary_ownership read_ordinary_ownership(const std::filesystem::path& metadata,
        const std::optional<s_code_patch>& code, const std::filesystem::path& dest,
        const t_json& projected_link);

    s_ordinary_journal initialise_ordinary_journal(const std::filesystem::path& ordinary_lift_root,
        const std::filesystem::path& discovery_journal, const t_json& session_inputs,
        const std::string& elf_hash, const std::vector<std::uint8_t>& original_image,
        const s_elf_mapping& original_mapping);

    s_aot_miss_response stage_session_aot_miss(
        const std::filesystem::path& executable_elf, const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& cache,
        const std::filesystem::path& dest, unsigned profile, unsigned workers,
        const std::string& elf_hash, unsigned sequence, const s_cache_miss_request& miss_request,
        unsigned table_limit, unsigned miss_budget, unsigned expanded_functions, bool stream_output,
        std::optional<c_sibling_tables>& sibling_tables, std::vector<s_replacement_prefix>& chain);
}
