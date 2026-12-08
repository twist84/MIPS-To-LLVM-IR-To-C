#pragma once

#include "ps2_backend/native_emit.h"
#include "ps2_backend/function_ownership.h"
#include "ps2_backend/projection.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace ps2_backend::native_patch_detail
{
    struct s_code_word
    {
        std::uint32_t original{}, projected{};
        unsigned timing{};
        std::uint32_t mask{};
    };

    struct s_guarded_table
    {
        std::uint32_t owner{}, guard{}, fallback{}, table{};
        std::vector<std::uint32_t> sequence, slots;
        std::set<std::uint32_t> roots;

        bool operator==(const s_guarded_table&) const = default;
    };

    struct s_structural_rewrite
    {
        std::uint32_t owner{}, helper{}, hook_owner{}, hook_pc{};
        std::map<std::uint32_t, std::set<std::uint32_t>> roots;
        std::set<std::uint32_t> original_blocks, borrowed, padding, words;
    };

    struct s_code_patch
    {
        t_json receipt;
        std::vector<std::uint8_t> image;
        std::set<std::uint32_t> changed;
        std::set<std::uint32_t> boot_changed;
        bool immediate_alu_only{};
        bool allow_injected{};
        std::map<std::uint32_t, s_code_word> rows;
        std::set<std::uint32_t> file_data;
        std::set<std::uint32_t> missing_original;
        std::vector<s_guarded_table> tables;
        std::optional<s_structural_rewrite> structure;
    };

    using t_wrapper_calls = std::map<std::uint32_t, std::uint32_t>;
    using t_wrapper_targets = std::map<std::uint32_t, t_wrapper_calls>;

    std::string hash_bytes(std::span<const std::uint8_t> bytes);

    std::string hex_word(std::uint32_t value);

    std::optional<std::uint32_t> mapped_word(std::span<const std::uint8_t> image,
        const s_elf_mapping& mapping, std::int64_t pc, bool executable);

    std::vector<s_guarded_table> guarded_tables(std::span<const std::uint8_t> image,
        const s_patch_inventory& inventory, const std::set<std::uint32_t>& missing);

    s_code_patch prepare_code_patch(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_data_patch_selection& selection,
        const std::filesystem::path& tools, bool allow_boot, bool allow_injected, bool allow_pairs);

    // Shared by projection certification and sparse owner admission.
    bool sparse_straight_replacement(const s_code_word& row);

    std::set<std::uint32_t> instruction_set(const t_json& fn, const char* key);

    t_wrapper_targets wrapper_candidates(const s_code_patch& patch, const t_json& original);

    std::set<std::uint32_t> certify_wrapper(const s_code_patch& patch,
        const t_wrapper_calls& calls, const t_json& original, const t_json& projected,
        std::uint32_t entry, const std::set<std::uint32_t>& all_words,
        const std::set<std::uint32_t>& all_blocks);

    std::set<std::uint32_t> certify_split_record(const s_structural_rewrite& structure,
        std::uint32_t entry, const t_json& fn, const std::set<std::uint32_t>& all_blocks);

    std::set<std::uint32_t> certify_trampoline(const s_code_patch& patch,
        const t_json& original, const t_json& projected,
        const std::set<std::uint32_t>& all_words, const std::set<std::uint32_t>& all_blocks,
        const t_wrapper_targets& wrappers);

    std::set<std::uint32_t> sparse_patch_owners(const s_code_patch& patch, const t_json& original);
}
