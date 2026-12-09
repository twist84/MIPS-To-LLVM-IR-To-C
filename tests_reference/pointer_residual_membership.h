#pragma once

#include "decoded_residual_membership.h"

namespace decoded_residual
{
inline t_counts review_pointers(const ee_reference::analysis::s_entry_audit& audit,
    const std::map<std::uint32_t, std::uint32_t>& instructions,
    const std::set<std::uint32_t>& entries)
{
    t_counts counts{{"targets", 0u}};
    for (const auto& record : audit.records)
    {
        if (record.disposition != ee_reference::analysis::e_entry_disposition::retain_candidate ||
            !record.pointer_only || entries.contains(record.address))
        {
            continue;
        }
        // Presence flags may overlap: count each candidate once, not once per slot.
        const std::string group = std::string(record.mixed_pointers != 0u ? "mixed" : "not_mixed") +
            (record.array_slots != 0u ? "_array" : "_no_array") +
            (record.family_memberships != 0u ? "_family" : "_no_family");
        const auto pc = record.address;
        const bool adjacent = (pc >= 4u && instructions.contains(pc - 4u)) ||
            (pc <= std::numeric_limits<std::uint32_t>::max() - 4u && instructions.contains(pc + 4u));
        const std::string membership = std::string(instructions.contains(pc) ? "decoded" : "absent") +
            (adjacent ? "_adjacent" : "_isolated");
        ++counts["targets"];
        ++counts[group + "_total"];
        ++counts[group + "_" + membership + "_" + std::string(
            ee_reference::analysis::pointer_flow_evidence_name(record.pointer_flow))];
    }
    return counts;
}
}
