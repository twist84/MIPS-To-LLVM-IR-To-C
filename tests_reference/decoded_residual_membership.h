#pragma once

#include "residual_flow.h"
#include <limits>
#include <map>
#include <set>

namespace decoded_residual
{
using t_counts = std::map<std::string, std::size_t>;

inline t_counts review(const ee_reference::elf::c_file& file,
    const ee_reference::analysis::s_entry_audit& audit,
    const std::map<std::uint32_t, std::uint32_t>& instructions,
    const std::set<std::uint32_t>& entries)
{
    t_counts counts{{"targets", 0u}};
    for (const auto& record : audit.records)
    {
        if (record.disposition != ee_reference::analysis::e_entry_disposition::retain_candidate ||
            entries.contains(record.address))
        {
            continue;
        }
        std::string group;
        for (const auto& [present, name] : {std::pair{record.frames != 0u, "frame"},
            std::pair{record.leaves != 0u, "leaf"}, std::pair{record.tail_stubs != 0u, "tail"}})
        {
            if (present)
            {
                if (!group.empty())
                {
                    group += '_';
                }
                group += name;
            }
        }
        if (group.empty())
        {
            continue;
        }
        group += record.pointers != 0u ? "_pointer" : "_plain";
        const auto pc = record.address;
        const bool adjacent = (pc >= 4u && instructions.contains(pc - 4u)) ||
            (pc <= std::numeric_limits<std::uint32_t>::max() - 4u && instructions.contains(pc + 4u));
        const std::string membership = std::string(instructions.contains(pc) ? "decoded" : "absent") +
            (adjacent ? "_adjacent" : "_isolated");
        ++counts["targets"];
        ++counts[group + "_total"];
        ++counts[group + "_" + membership + "_" + residual_flow::flow_result(file, pc)];
    }
    return counts;
}
}
