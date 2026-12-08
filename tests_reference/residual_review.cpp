#include "discovery_reconciliation.h"
#include <string>
namespace ref = ee_reference::analysis;
using t_counts = std::map<std::string, std::size_t>;

std::string flow_result(const ee_reference::elf::c_file& file, std::uint32_t address)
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

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        return 1;
    }
    const auto bytes = reconciliation::read_bytes(argv[1], reconciliation::max_input);
    const auto list = reconciliation::read_bytes(argv[2], reconciliation::max_list);
    if (!bytes || !list)
    {
        return 1;
    }
    const auto file = ee_reference::elf::c_file::open(*bytes);
    const auto inventory = reconciliation::parse_provenance(std::string_view(
        reinterpret_cast<const char*>(list->data()), list->size()), reconciliation::elf_fingerprint(*bytes));
    if (!file || !inventory)
    {
        return 1;
    }
    const auto audit = ref::audit_entry_candidates(*file, {}, ref::e_pointer_scan_policy::include_mixed_wax);
    if (!audit)
    {
        return 1;
    }
    std::set<std::uint32_t> production, reference_entries;
    for (const auto& [address, sources] : *inventory)
    {
        (void)sources;
        production.insert(address);
    }
    const auto summary = reconciliation::compare(*file, *audit, production);
    if (!summary)
    {
        return 1;
    }
    t_counts counts;
    for (const auto& record : audit->records)
    {
        if (!reference_entries.insert(record.address).second)
        {
            return 1;
        }
        if (production.contains(record.address))
        {
            continue;
        }
        if (record.disposition != ref::e_entry_disposition::retain_candidate)
        {
            ++counts[std::string("reference_only_") + std::string(ref::entry_disposition_name(record.disposition))];
            continue;
        }
        ++counts["reference_only_retained"];
        if (record.pointer_only)
        {
            ++counts["pointer_only"];
            ++counts["pointer_flow_" + std::string(ref::pointer_flow_evidence_name(record.pointer_flow))];
        }
        else
        {
            ++counts["other_retained"];
            // Exact presence mask; no double counting of multiple observations.
            std::string evidence;
            for (const auto& [present, name] : std::array<std::pair<bool, std::string_view>, 7>{{
                {record.elf_entries != 0u, "entry"}, {record.symbols != 0u, "symbol"},
                {record.calls != 0u, "call"}, {record.frames != 0u, "frame"},
                {record.leaves != 0u, "leaf"}, {record.tail_stubs != 0u, "tail"},
                {record.pointers != 0u, "pointer"}}})
            {
                if (present)
                {
                    if (!evidence.empty())
                    {
                        evidence += '_';
                    }
                    evidence += name;
                }
            }
            ++counts["other_evidence_" + evidence];
            ++counts["other_flow_" + flow_result(*file, record.address)];
        }
    }
    for (const auto& [address, sources] : *inventory)
    {
        if (reference_entries.contains(address))
        {
            continue;
        }
        ++counts["production_only"];
        if (sources[3])
        {
            ++counts["production_only_address_taken"];
        }
        const auto mapping = ref::map_executable(*file, address, 4u);
        if (!mapping)
        {
            ++counts["production_only_unmapped"];
            continue;
        }
        ++counts["production_only_mapped"];
        const auto selector = ee_reference::decode_ee(ee_reference::elf::detail::u32(mapping->bytes, 0u)).status;
        switch (selector)
        {
        case ee_reference::e_selector_status::recognized: ++counts["production_selector_recognized"]; break;
        case ee_reference::e_selector_status::outside_observed_support: ++counts["production_selector_outside"]; break;
        case ee_reference::e_selector_status::literal: ++counts["production_selector_literal"]; break;
        case ee_reference::e_selector_status::unknown: ++counts["production_selector_unknown"]; break;
        }
        ++counts["production_flow_" + flow_result(*file, address)];
    }
    if (counts["reference_only_retained"] != summary->reference_only[0] ||
        counts["reference_only_withhold_data_hint"] != summary->reference_only[1] ||
        counts["reference_only_conflicting_evidence"] != summary->reference_only[2] ||
        counts["production_only_mapped"] != summary->production_only_mapped ||
        counts["production_only_unmapped"] != summary->production_only_unmapped)
    {
        return 1;
    }
    for (const auto& [key, value] : counts)
    {
        std::cout << key << '=' << value << '\n';
    }
    return 0;
}
