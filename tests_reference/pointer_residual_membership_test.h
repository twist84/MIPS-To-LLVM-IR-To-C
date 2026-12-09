#pragma once

#include "pointer_residual_membership.h"

namespace decoded_residual
{
inline bool check_pointer_membership()
{
    namespace ref = ee_reference::analysis;
    constexpr std::array<std::string_view, 8> groups{
        "not_mixed_no_array_no_family", "not_mixed_no_array_family",
        "not_mixed_array_no_family", "not_mixed_array_family",
        "mixed_no_array_no_family", "mixed_no_array_family",
        "mixed_array_no_family", "mixed_array_family"};
    constexpr std::array<std::string_view, 4> memberships{
        "absent_isolated", "absent_adjacent", "decoded_isolated", "decoded_adjacent"};
    constexpr std::array flows{ref::e_pointer_flow_evidence::return_candidate,
        ref::e_pointer_flow_evidence::incomplete_flow, ref::e_pointer_flow_evidence::node_limit,
        ref::e_pointer_flow_evidence::unresolved_transfer, ref::e_pointer_flow_evidence::no_return,
        ref::e_pointer_flow_evidence::not_examined};
    ref::s_entry_audit audit;
    std::map<std::uint32_t, std::uint32_t> instructions;
    t_counts expected{{"targets", groups.size() * memberships.size() * flows.size()}};
    std::uint32_t pc = 0x1000u;
    for (std::size_t group = 0; group < groups.size(); ++group)
    {
        expected[std::string(groups[group]) + "_total"] = memberships.size() * flows.size();
        for (std::size_t membership = 0; membership < memberships.size(); ++membership)
        {
            for (const auto flow : flows)
            {
                ref::s_entry_audit_record record;
                record.address = pc;
                record.pointers = 4u;
                record.pointer_only = true;
                record.mixed_pointers = (group & 4u) != 0u ? 2u : 0u;
                record.array_slots = (group & 2u) != 0u ? 3u : 0u;
                record.family_memberships = (group & 1u) != 0u ? 2u : 0u;
                record.pointer_flow = flow;
                audit.records.push_back(record);
                if ((membership & 2u) != 0u)
                {
                    instructions.emplace(pc, 1u);
                }
                if ((membership & 1u) != 0u)
                {
                    instructions.emplace(pc + 4u, 1u);
                }
                expected[std::string(groups[group]) + "_" + std::string(memberships[membership]) + "_" +
                    std::string(ref::pointer_flow_evidence_name(flow))] = 1u;
                pc += 16u;
            }
        }
    }
    auto excluded = audit.records.front();
    excluded.address = pc;
    audit.records.push_back(excluded);
    const std::set<std::uint32_t> entries{pc};
    excluded.address += 16u;
    excluded.disposition = ref::e_entry_disposition::withhold_data_hint;
    audit.records.push_back(excluded);
    excluded.address += 16u;
    excluded.disposition = ref::e_entry_disposition::conflicting_evidence;
    audit.records.push_back(excluded);
    excluded.address += 16u;
    excluded.disposition = ref::e_entry_disposition::retain_candidate;
    excluded.pointer_only = false;
    audit.records.push_back(excluded);
    return review_pointers(audit, instructions, entries) == expected;
}
}
