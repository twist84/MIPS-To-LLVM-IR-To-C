#pragma once

#include <ee_reference/entry_audit.hpp>
#include <string>

namespace residual_flow
{
namespace ref = ee_reference::analysis;
inline std::string flow_result(const ee_reference::elf::c_file& file, std::uint32_t address)
{
    const auto flow = ref::inspect_ee_elf_flow(file, address, {}, 64u, 16000000u,
        ref::e_ee_flow_policy::intraprocedural_candidates);
    if (!flow)
    {
        return flow.error() == ref::e_ee_flow_error::node_limit ? "node_limit" : "incomplete_flow";
    }
    const auto boundaries = ref::observe_pointer_flow_boundaries(*flow);
    if (boundaries.first_incomplete_pc)
    {
        return "incomplete_flow";
    }
    if (boundaries.unresolved != 0u)
    {
        return "unresolved_transfer";
    }
    return boundaries.returns != 0u ? "return_candidate" : "no_return";
}
}
