#include "discovery_reconciliation.h"
#include "pointer_residual_membership_test.h"
#include "production_residual_review.h"
#include <limits>
#include <string>

namespace ref = ee_reference::analysis;
using t_counts = std::map<std::string, std::size_t>;

// Read-only projection of the pinned EEIDXC02 format. The production
// audit must validate the same cache first; this is not a replacement loader.
struct s_snapshot
{
    std::map<std::uint32_t, std::uint32_t> instructions;
    std::set<std::uint32_t> entries;
};

std::optional<s_snapshot> read_snapshot(std::span<const std::uint8_t> bytes, std::uint64_t fingerprint)
{
    constexpr std::string_view magic = "EEIDXC02";
    if (bytes.size() < 36u || !std::equal(magic.begin(), magic.end(), bytes.begin()))
    {
        return std::nullopt;
    }
    const auto word = [&](std::size_t offset) { return ee_reference::elf::detail::u32(bytes, offset); };
    if ((std::uint64_t{word(12u)} << 32u | word(8u)) != fingerprint || fingerprint == 0u)
    {
        return std::nullopt;
    }
    const std::array counts{word(16u), word(20u), word(24u), word(28u), word(32u)};
    // Only inspect the decoded-word and entry prefix. The full production
    // audit is responsible for the trailing indirect-transfer records.
    const std::uint64_t prefix_size = 36u + std::uint64_t{counts[0]} * 8u +
        std::uint64_t{counts[1]} * 4u;
    for (std::size_t index = 0u; index < counts.size(); ++index)
    {
        if (counts[index] > 8000000u)
        {
            return std::nullopt;
        }
    }
    if (prefix_size > bytes.size())
    {
        return std::nullopt;
    }
    s_snapshot result;
    std::size_t offset = 36u;
    for (std::uint32_t index = 0u; index < counts[0]; ++index, offset += 8u)
    {
        const auto pc = word(offset);
        if (pc % 4u != 0u || !result.instructions.emplace(pc, word(offset + 4u)).second)
        {
            return std::nullopt;
        }
    }
    for (std::uint32_t index = 0u; index < counts[1]; ++index, offset += 4u)
    {
        const auto pc = word(offset);
        if (pc % 4u != 0u || !result.entries.insert(pc).second)
        {
            return std::nullopt;
        }
    }
    return result;
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--pointer-membership-contract")
    {
        return decoded_residual::check_pointer_membership() ? 0 : 1;
    }
    const bool membership = argc == 5 && std::string_view(argv[4]) == "--residual-membership";
    const bool pointer_membership = argc == 5 && std::string_view(argv[4]) == "--pointer-membership";
    const bool production_membership = argc == 5 && std::string_view(argv[4]) == "--production-membership";
    if (argc != 4 && !membership && !pointer_membership && !production_membership)
    {
        return 1;
    }
    const auto bytes = reconciliation::read_bytes(argv[1], reconciliation::max_input);
    const auto cache = reconciliation::read_bytes(argv[2], reconciliation::max_input);
    const auto list = reconciliation::read_bytes(argv[3], reconciliation::max_list);
    if (!bytes || !cache || !list)
    {
        return 1;
    }
    const auto fingerprint = reconciliation::elf_fingerprint(*bytes);
    const auto file = ee_reference::elf::c_file::open(*bytes);
    const auto snapshot = read_snapshot(*cache, fingerprint);
    const auto inventory = reconciliation::parse_provenance(std::string_view(
        list->empty() ? "" : reinterpret_cast<const char*>(list->data()), list->size()), fingerprint);
    if (!file || !snapshot || !inventory || snapshot->entries.size() != inventory->size())
    {
        return 1;
    }
    for (const auto& [pc, sources] : *inventory)
    {
        (void)sources;
        if (!snapshot->entries.contains(pc))
        {
            return 1;
        }
    }
    const auto audit = ref::audit_entry_candidates(*file, {}, ref::e_pointer_scan_policy::include_mixed_wax);
    if (!audit)
    {
        return 1;
    }
    if (production_membership)
    {
        std::set<std::uint32_t> address_taken;
        for (const auto& [pc, sources] : *inventory)
        {
            if (sources[3])
            {
                address_taken.insert(pc);
            }
        }
        const auto counts = production_residual::review(*file, *audit, snapshot->entries,
            address_taken, snapshot->instructions);
        if (!counts)
        {
            return 1;
        }
        for (const auto& [key, value] : *counts)
        {
            std::cout << key << '=' << value << '\n';
        }
        return 0;
    }
    if (pointer_membership)
    {
        for (const auto& [key, value] : decoded_residual::review_pointers(*audit,
            snapshot->instructions, snapshot->entries))
        {
            std::cout << key << '=' << value << '\n';
        }
        return 0;
    }
    if (membership)
    {
        for (const auto& [key, value] : decoded_residual::review(*file, *audit,
            snapshot->instructions, snapshot->entries))
        {
            std::cout << key << '=' << value << '\n';
        }
        return 0;
    }
    const auto seeds = ref::discover_entries(*file, true);
    if (!seeds)
    {
        return 1;
    }
    std::map<std::uint32_t, std::size_t> residuals;
    for (const auto& record : audit->records)
    {
        if (record.disposition == ref::e_entry_disposition::retain_candidate && record.calls != 0u &&
            !snapshot->entries.contains(record.address))
        {
            residuals.emplace(record.address, record.calls);
        }
    }
    t_counts counts;
    counts["targets"] = residuals.size();
    std::map<std::uint32_t, std::size_t> observed;
    std::set<std::uint32_t> targets_with_decoded_source;
    for (const auto& seed : seeds->entries)
    {
        if (seed.evidence != ref::e_entry_evidence::direct_jal || !residuals.contains(seed.address))
        {
            continue;
        }
        if (!seed.source_pc || !seed.source_word)
        {
            return 1;
        }
        const auto pc = *seed.source_pc;
        const auto found = snapshot->instructions.find(pc);
        ++observed[seed.address];
        ++counts["site_observations"];
        if (found != snapshot->instructions.end())
        {
            ++counts[found->second == *seed.source_word ? "site_decoded_same_word" : "site_decoded_different_word"];
            targets_with_decoded_source.insert(seed.address);
        }
        else
        {
            const bool adjacent = (pc >= 4u && snapshot->instructions.contains(pc - 4u)) ||
                (pc <= std::numeric_limits<std::uint32_t>::max() - 4u && snapshot->instructions.contains(pc + 4u));
            ++counts[adjacent ? "site_absent_adjacent" : "site_absent_isolated"];
        }
    }
    if (observed != residuals)
    {
        return 1;
    }
    for (const auto& [target, sites] : residuals)
    {
        (void)sites;
        ++counts[snapshot->instructions.contains(target) ? "target_decoded" : "target_not_decoded"];
        ++counts[targets_with_decoded_source.contains(target) ? "target_has_decoded_source" : "target_no_decoded_source"];
    }
    for (const auto& [key, value] : counts)
    {
        std::cout << key << '=' << value << '\n';
    }
    return 0;
}
