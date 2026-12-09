#pragma once

#include <ee_reference/entry_audit.hpp>
#include <array>
#include <map>
#include <set>
#include <string>

namespace production_residual
{
using t_counts = std::map<std::string, std::size_t>;
using t_masks = std::map<std::uint32_t, unsigned>;

// Observe seed witnesses only. The production audit has already applied
// production admission; this is not a second function-start predicate.
inline bool observe_sources(const ee_reference::elf::c_file& file, t_masks& masks)
{
    std::size_t budget = 8000000u;
    for (std::size_t index = 0u; index < file.header().phnum; ++index)
    {
        const auto program = file.program(index);
        if (!program)
        {
            return false;
        }
        if (program->type != ee_reference::elf::pt_load)
        {
            continue;
        }
        const auto bytes = file.program_bytes(index);
        if (!bytes || bytes->size() / 4u > budget)
        {
            return false;
        }
        budget -= bytes->size() / 4u;
        std::array<std::uint32_t, 32> high{}, at{};
        std::array<bool, 32> valid{};
        for (std::size_t offset = 0u; offset + 4u <= bytes->size(); offset += 4u)
        {
            const auto word = ee_reference::elf::detail::u32(*bytes, offset);
            if (const auto found = masks.find(word); found != masks.end())
            {
                found->second |= 1u;
            }
            const auto op = word >> 26u;
            const auto rs = (word >> 21u) & 31u;
            const auto rt = (word >> 16u) & 31u;
            const auto position = static_cast<std::uint32_t>(offset);
            if (op == 15u)
            {
                high[rt] = (word & 0xffffu) << 16u;
                at[rt] = position;
                valid[rt] = true;
            }
            else if ((op == 9u || op == 13u) && valid[rs] && position - at[rs] <= 64u)
            {
                auto low = word & 0xffffu;
                if (op == 9u && (low & 0x8000u) != 0u)
                {
                    low |= 0xffff0000u;
                }
                if (const auto found = masks.find(high[rs] + low); found != masks.end())
                {
                    found->second |= op == 9u ? 2u : 4u;
                }
            }
        }
    }
    return true;
}

inline std::optional<t_counts> review(const ee_reference::elf::c_file& file,
    const ee_reference::analysis::s_entry_audit& audit,
    const std::set<std::uint32_t>& entries, const std::set<std::uint32_t>& address_taken,
    const std::map<std::uint32_t, std::uint32_t>& instructions)
{
    std::set<std::uint32_t> reference_entries;
    for (const auto& record : audit.records)
    {
        if (!reference_entries.insert(record.address).second)
        {
            return std::nullopt;
        }
    }
    t_masks masks;
    for (const auto pc : entries)
    {
        if (!reference_entries.contains(pc))
        {
            masks.emplace(pc, 0u);
        }
    }
    if (!observe_sources(file, masks))
    {
        return std::nullopt;
    }
    constexpr std::array<std::string_view, 8> names{"none", "word", "addiu", "word_addiu",
        "ori", "word_ori", "addiu_ori", "word_addiu_ori"};
    t_counts counts{{"targets", masks.size()}};
    for (const auto& [pc, mask] : masks)
    {
        const std::string group = std::string(address_taken.contains(pc) ? "address_taken_" : "other_") +
            std::string(names[mask]);
        ++counts[group + "_total"];
        ++counts[group + (instructions.contains(pc) ? "_decoded" : "_absent")];
    }
    return counts;
}
}
