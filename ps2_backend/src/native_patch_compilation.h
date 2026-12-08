#pragma once

#include "native_patch_detail.h"

#include <filesystem>
#include <string_view>

namespace ps2_backend::native_patch_detail
{
    struct s_pair_lift
    {
        t_json function;
        std::filesystem::path module;
    };

    struct s_raw_lift_candidate
    {
        std::filesystem::path module, elf;
        t_json inputs, function, words, digest;
    };

    struct s_raw_lift_cache
    {
        std::filesystem::path root;
        t_json lowering;
        std::map<std::string, s_raw_lift_candidate> pending;
        unsigned hits{}, misses{};
    };

    struct s_live_owner
    {
        std::uint32_t entry{}, original_owner{};
        std::set<std::uint32_t> words, blocks, added;
        bool paired{};
    };

    s_pair_lift lift_pair_arm(const std::filesystem::path& recompiler,
        const std::filesystem::path& elf, const std::filesystem::path& folder, std::uint32_t entry,
        s_raw_lift_cache* cache = nullptr, bool ordinary_discovery = false);

    void publish_raw_lifts(const s_raw_lift_cache& cache);

    std::string patch_cache_key(const t_json& inputs);

    std::string patch_stage_locator(const t_json& inputs);

    void require_patch_cache_directory(const std::filesystem::path& directory);

    std::vector<s_live_owner> read_live_owners(const std::filesystem::path& stage, const t_json& admission);

    t_json prepare_live_group_plan(const std::filesystem::path& elf, const s_code_patch& code,
        const s_data_patch_selection& selection, const std::optional<s_data_patch_selection>& ram,
        const std::filesystem::path& stage, const t_json& admission);

    std::string live_field(std::string_view value);

    t_json patch_stage_receipt(t_json receipt, const std::filesystem::path& folder, bool restore);

    t_json patch_stage_files(const std::filesystem::path& folder, const t_json& inputs,
        const t_json& receipt);

    std::optional<t_json> restore_patch_stage(const std::filesystem::path& cache,
        const std::filesystem::path& target, const t_json& inputs);

    void publish_patch_stage(const std::filesystem::path& cache,
        const std::filesystem::path& source, const t_json& inputs, const t_json& live_receipt);

    t_json link_code_patch(const s_code_patch& patch, const std::filesystem::path& original_elf,
        const std::filesystem::path& metadata,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& base, const std::filesystem::path& dest, unsigned profile, unsigned workers,
        bool sparse, bool overlay, bool jit, s_raw_lift_cache* raw_cache);
}
