#pragma once

#include <ee_reference/entry_audit.hpp>

#include <array>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <vector>

namespace reconciliation
{
namespace reference = ee_reference::analysis;
constexpr std::size_t max_entries = 1000000u;
constexpr std::size_t max_input = 256u * 1024u * 1024u;
constexpr std::size_t max_list = 16u * 1024u * 1024u;
constexpr std::size_t max_mapping_work = 16000000u;

struct s_summary
{
    // retain_candidate, withhold_data_hint, conflicting_evidence.
    std::array<std::size_t, 3> shared{};
    std::array<std::size_t, 3> reference_only{};
    std::size_t production_only_mapped = 0u;
    std::size_t production_only_unmapped = 0u;
};

inline std::optional<std::set<std::uint32_t>> parse_entries(std::string_view text)
{
    if (text.size() > max_list)
    {
        return std::nullopt;
    }
    std::set<std::uint32_t> result;
    while (!text.empty())
    {
        const auto end = text.find('\n');
        auto line = text.substr(0u, end);
        text = end == text.npos ? std::string_view{} : text.substr(end + 1u);
        if (line.ends_with('\r'))
        {
            line.remove_suffix(1u);
        }
        if (!line.starts_with("0x") || line.size() < 3u || line.size() > 10u)
        {
            return std::nullopt;
        }
        line.remove_prefix(2u);
        std::uint32_t address = 0u;
        const auto converted = std::from_chars(line.data(), line.data() + line.size(), address, 16);
        if (converted.ec != std::errc{} || converted.ptr != line.data() + line.size() ||
            address % 4u != 0u || result.size() >= max_entries || !result.insert(address).second)
        {
            return std::nullopt;
        }
    }
    return result;
}

inline bool check_parser()
{
    const auto valid = parse_entries("0x1000\r\n0x80100000\n");
    if (!valid || *valid != std::set<std::uint32_t>{0x1000u, 0x80100000u} ||
        !parse_entries("") || !parse_entries("0x0"))
    {
        return false;
    }
    for (const auto invalid : {"1000", "0x1001", "0x100000000", "0x",
        "0x1000\n0x00001000\n", "0x1000 junk", "\n", "0x1000\n\n"})
    {
        if (parse_entries(invalid))
        {
            return false;
        }
    }
    return true;
}

inline std::optional<s_summary> compare(const ee_reference::elf::c_file& file,
    const reference::s_entry_audit& audit, const std::set<std::uint32_t>& production)
{
    s_summary result;
    if (production.size() > max_entries || audit.records.size() > max_entries)
    {
        return std::nullopt;
    }
    std::set<std::uint32_t> reference_entries;
    std::array<std::size_t, 3> counts{};
    for (const auto& record : audit.records)
    {
        std::size_t disposition = 0u;
        switch (record.disposition)
        {
        case reference::e_entry_disposition::retain_candidate: disposition = 0u; break;
        case reference::e_entry_disposition::withhold_data_hint: disposition = 1u; break;
        case reference::e_entry_disposition::conflicting_evidence: disposition = 2u; break;
        default: return std::nullopt;
        }
        if (!reference_entries.insert(record.address).second)
        {
            return std::nullopt;
        }
        ++counts[disposition];
        if (production.contains(record.address))
        {
            ++result.shared[disposition];
        }
        else
        {
            ++result.reference_only[disposition];
        }
    }
    if (counts != std::array<std::size_t, 3>{audit.retained, audit.withheld, audit.conflicts})
    {
        return std::nullopt;
    }
    auto budget = max_mapping_work;
    const auto cost = static_cast<std::size_t>(file.header().phnum);
    for (const auto address : production)
    {
        if (reference_entries.contains(address))
        {
            continue;
        }
        if (cost > budget)
        {
            return std::nullopt;
        }
        budget -= cost;
        if (reference::map_executable(file, address, 4u))
        {
            ++result.production_only_mapped;
        }
        else
        {
            ++result.production_only_unmapped;
        }
    }
    const auto total = result.shared[0] + result.shared[1] + result.shared[2] +
        result.production_only_mapped + result.production_only_unmapped;
    if (total != production.size())
    {
        return std::nullopt;
    }
    return result;
}

inline std::optional<std::vector<std::uint8_t>> read_bytes(const char* path, std::size_t limit)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    const auto end = stream.tellg();
    if (!stream || end < std::streampos(0) ||
        static_cast<std::uint64_t>(static_cast<std::streamoff>(end)) > limit)
    {
        return std::nullopt;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(static_cast<std::streamoff>(end)));
    stream.seekg(0);
    if (!bytes.empty() &&
        !stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
    {
        return std::nullopt;
    }
    if (!stream || stream.peek() != std::char_traits<char>::eof())
    {
        return std::nullopt;
    }
    return bytes;
}

// Match the existing EEIDXC02 cache fingerprint. This is an identity
// consistency check, not a cryptographic authentication of the export.
inline std::uint64_t elf_fingerprint(std::span<const std::uint8_t> bytes)
{
    std::uint64_t hash = UINT64_C(14695981039346656037);
    for (const auto byte : bytes)
    {
        hash ^= byte;
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

constexpr std::array<std::string_view, 8> source_names{
    "elf_entry", "stt_func", "direct_call", "address_taken_heuristic",
    "static_indirect_call", "runtime_cache_miss", "runtime_table_sibling",
    "unattributed"};
using t_sources = std::array<bool, source_names.size()>;
using t_inventory = std::map<std::uint32_t, t_sources>;

inline std::string_view take_line(std::string_view& text)
{
    const auto end = text.find('\n');
    auto line = text.substr(0u, end);
    text = end == text.npos ? std::string_view{} : text.substr(end + 1u);
    if (line.ends_with('\r'))
    {
        line.remove_suffix(1u);
    }
    return line;
}

inline std::optional<t_inventory> parse_provenance(std::string_view text,
    std::uint64_t expected_fingerprint)
{
    if (text.size() > max_list || expected_fingerprint == 0u)
    {
        return std::nullopt;
    }
    constexpr std::string_view prefix = "EEIDXC02\t";
    auto header = take_line(text);
    if (!header.starts_with(prefix) || header.size() != prefix.size() + 16u)
    {
        return std::nullopt;
    }
    header.remove_prefix(prefix.size());
    std::uint64_t fingerprint = 0u;
    const auto converted = std::from_chars(header.data(), header.data() + header.size(),
        fingerprint, 16);
    if (converted.ec != std::errc{} || converted.ptr != header.data() + header.size() ||
        fingerprint != expected_fingerprint)
    {
        return std::nullopt;
    }
    t_inventory result;
    while (!text.empty())
    {
        const auto line = take_line(text);
        const auto tab = line.find('\t');
        if (tab == line.npos || tab < 3u || tab > 10u)
        {
            return std::nullopt;
        }
        const auto entry = parse_entries(line.substr(0u, tab));
        if (!entry || entry->size() != 1u || result.size() >= max_entries)
        {
            return std::nullopt;
        }
        auto labels = line.substr(tab + 1u);
        t_sources sources{};
        if (labels == "-")
        {
            sources.back() = true;
        }
        else
        {
            if (labels.empty() || labels.ends_with(','))
            {
                return std::nullopt;
            }
            while (!labels.empty())
            {
                const auto comma = labels.find(',');
                const auto label = labels.substr(0u, comma);
                labels = comma == labels.npos ? std::string_view{} : labels.substr(comma + 1u);
                std::size_t index = 0u;
                for (; index + 1u < source_names.size(); ++index)
                {
                    if (label == source_names[index])
                    {
                        break;
                    }
                }
                if (index + 1u == source_names.size() || sources[index])
                {
                    return std::nullopt;
                }
                sources[index] = true;
            }
        }
        if (!result.emplace(*entry->begin(), sources).second)
        {
            return std::nullopt;
        }
    }
    return result;
}

// Five disjoint membership buckets: the three shared dispositions,
// mapped production-only, unmapped production-only. Source columns
// overlap intentionally; unique entries are counted separately.
struct s_provenance_summary
{
    std::array<std::size_t, 5> unique{};
    std::array<std::array<std::size_t, source_names.size()>, 5> sources{};
    std::array<std::size_t, 5> multiple_sources{};
};

inline std::optional<s_provenance_summary> classify_provenance(
    const ee_reference::elf::c_file& file, const reference::s_entry_audit& audit,
    const t_inventory& inventory, const s_summary& summary)
{
    if (inventory.size() > max_entries || audit.records.size() > max_entries)
    {
        return std::nullopt;
    }
    std::map<std::uint32_t, std::size_t> dispositions;
    for (const auto& record : audit.records)
    {
        std::size_t bucket = 0u;
        switch (record.disposition)
        {
        case reference::e_entry_disposition::retain_candidate: bucket = 0u; break;
        case reference::e_entry_disposition::withhold_data_hint: bucket = 1u; break;
        case reference::e_entry_disposition::conflicting_evidence: bucket = 2u; break;
        default: return std::nullopt;
        }
        if (!dispositions.emplace(record.address, bucket).second)
        {
            return std::nullopt;
        }
    }
    s_provenance_summary result;
    auto budget = max_mapping_work;
    const auto cost = static_cast<std::size_t>(file.header().phnum);
    for (const auto& [address, sources] : inventory)
    {
        const auto found = dispositions.find(address);
        std::size_t bucket = 0u;
        if (found != dispositions.end())
        {
            bucket = found->second;
        }
        else
        {
            if (cost > budget)
            {
                return std::nullopt;
            }
            budget -= cost;
            bucket = reference::map_executable(file, address, 4u) ? 3u : 4u;
        }
        ++result.unique[bucket];
        std::size_t labels = 0u;
        for (std::size_t index = 0u; index < sources.size(); ++index)
        {
            if (sources[index])
            {
                ++labels;
                ++result.sources[bucket][index];
            }
        }
        if (labels == 0u || (sources.back() && labels != 1u))
        {
            return std::nullopt;
        }
        result.multiple_sources[bucket] += labels > 1u ? 1u : 0u;
    }
    const std::array<std::size_t, 5> expected{summary.shared[0], summary.shared[1],
        summary.shared[2], summary.production_only_mapped, summary.production_only_unmapped};
    if (result.unique != expected)
    {
        return std::nullopt;
    }
    return result;
}

inline bool check_provenance_parser()
{
    constexpr std::array<std::uint8_t, 1> bytes{'a'};
    constexpr std::uint64_t expected = UINT64_C(0xaf63dc4c8601ec8c);
    if (elf_fingerprint(bytes) != expected)
    {
        return false;
    }
    const auto valid = parse_provenance(
        "EEIDXC02\taf63dc4c8601ec8c\r\n"
        "0x1000\telf_entry,stt_func,direct_call\r\n"
        "0x2000\taddress_taken_heuristic,static_indirect_call\n"
        "0x3000\truntime_cache_miss,runtime_table_sibling\n"
        "0x4000\t-\n", expected);
    if (!valid || valid->size() != 4u ||
        valid->at(0x1000u) != t_sources{true, true, true, false, false, false, false, false} ||
        valid->at(0x2000u) != t_sources{false, false, false, true, true, false, false, false} ||
        valid->at(0x3000u) != t_sources{false, false, false, false, false, true, true, false} ||
        valid->at(0x4000u) != t_sources{false, false, false, false, false, false, false, true})
    {
        return false;
    }
    for (const auto invalid : {
        "EEIDXC02\taf63dc4c8601ec8d\n",
        "EEIDXC02\taf63dc4c8601ec8c\n0x1001\t-",
        "EEIDXC02\taf63dc4c8601ec8c\n0x1000\tunknown",
        "EEIDXC02\taf63dc4c8601ec8c\n0x1000\telf_entry,elf_entry",
        "EEIDXC02\taf63dc4c8601ec8c\n0x1000\telf_entry,",
        "EEIDXC02\taf63dc4c8601ec8c\n0x1000\t,elf_entry",
        "EEIDXC02\taf63dc4c8601ec8c\n0x1000\t",
        "EEIDXC02\taf63dc4c8601ec8c\n0x1000\tunattributed,elf_entry",
        "EEIDXC02\taf63dc4c8601ec8c\n0x1000\t-\n0x00001000\t-"})
    {
        if (parse_provenance(invalid, expected))
        {
            return false;
        }
    }
    return parse_provenance("EEIDXC02\taf63dc4c8601ec8c\n", expected).has_value();
}

constexpr std::array<std::string_view, 16> reference_evidence_names{
    "elf_entry", "symbol", "call", "frame", "leaf", "tail_stub",
    "pointer", "array_slot", "family_member", "mixed_pointer",
    "pointer_only", "path_hint", "text_hint", "identifier_hint",
    "small_scalar_hint", "section_conflict"};

struct s_reference_evidence_summary
{
    // Shared retained/withheld/conflicting, followed by reference-only
    // retained/withheld/conflicting. Columns count records, not hits.
    std::array<std::size_t, 6> unique{};
    std::array<std::array<std::size_t, reference_evidence_names.size()>, 6> evidence{};
};

inline std::optional<s_reference_evidence_summary> classify_reference_evidence(
    const reference::s_entry_audit& audit, const std::set<std::uint32_t>& production,
    const s_summary& summary)
{
    if (audit.records.size() > max_entries || production.size() > max_entries)
    {
        return std::nullopt;
    }
    s_reference_evidence_summary result;
    std::set<std::uint32_t> seen;
    for (const auto& record : audit.records)
    {
        std::size_t bucket = 0u;
        switch (record.disposition)
        {
        case reference::e_entry_disposition::retain_candidate: bucket = 0u; break;
        case reference::e_entry_disposition::withhold_data_hint: bucket = 1u; break;
        case reference::e_entry_disposition::conflicting_evidence: bucket = 2u; break;
        default: return std::nullopt;
        }
        if (!seen.insert(record.address).second)
        {
            return std::nullopt;
        }
        if (!production.contains(record.address))
        {
            bucket += 3u;
        }
        ++result.unique[bucket];
        const std::array<bool, reference_evidence_names.size()> observed{
            record.elf_entries != 0u, record.symbols != 0u, record.calls != 0u,
            record.frames != 0u, record.leaves != 0u, record.tail_stubs != 0u,
            record.pointers != 0u, record.array_slots != 0u,
            record.family_memberships != 0u, record.mixed_pointers != 0u,
            record.pointer_only, record.path_bytes.has_value(),
            record.text_bytes.has_value(), record.identifier_bytes.has_value(),
            record.small_scalar_words.has_value(), record.section_conflicts != 0u};
        for (std::size_t index = 0u; index < observed.size(); ++index)
        {
            result.evidence[bucket][index] += observed[index] ? 1u : 0u;
        }
    }
    const std::array<std::size_t, 6> expected{summary.shared[0], summary.shared[1],
        summary.shared[2], summary.reference_only[0], summary.reference_only[1],
        summary.reference_only[2]};
    if (result.unique != expected)
    {
        return std::nullopt;
    }
    return result;
}

inline int run(const char* elf_path, const char* entry_path, bool with_provenance = false)
{
    const auto bytes = read_bytes(elf_path, max_input);
    const auto list = read_bytes(entry_path, max_list);
    if (!bytes || !list)
    {
        std::cerr << "Cannot read bounded reconciliation inputs\n";
        return 1;
    }
    const auto file = ee_reference::elf::c_file::open(*bytes);
    const std::string_view input(
        list->empty() ? "" : reinterpret_cast<const char*>(list->data()), list->size());
    std::optional<t_inventory> provenance;
    std::optional<std::set<std::uint32_t>> entries;
    if (with_provenance)
    {
        provenance = parse_provenance(input, elf_fingerprint(*bytes));
        if (provenance)
        {
            entries.emplace();
            for (const auto& [address, sources] : *provenance)
            {
                (void)sources;
                entries->insert(address);
            }
        }
    }
    else
    {
        entries = parse_entries(input);
    }
    if (!file || !entries)
    {
        std::cerr << "Invalid ELF or entry inventory\n";
        return 1;
    }
    const auto audit = reference::audit_entry_candidates(*file, {},
        reference::e_pointer_scan_policy::include_mixed_wax);
    if (!audit)
    {
        std::cerr << "Reference candidate audit did not complete\n";
        return 1;
    }
    const auto summary = compare(*file, *audit, *entries);
    if (!summary)
    {
        std::cerr << "Reconciliation accounting or mapping budget failed\n";
        return 1;
    }
    const auto reference_evidence = classify_reference_evidence(*audit, *entries, *summary);
    if (!reference_evidence)
    {
        std::cerr << "Reference evidence accounting failed\n";
        return 1;
    }
    std::optional<s_provenance_summary> classified;
    if (provenance)
    {
        classified = classify_provenance(*file, *audit, *provenance, *summary);
        if (!classified)
        {
            std::cerr << "Provenance accounting failed\n";
            return 1;
        }
    }
    // Aggregate-only stdout. No paths, code, names or guest addresses.
    std::cout << "production_entries=" << entries->size()
              << " reference_records=" << audit->records.size()
              << " shared_retained=" << summary->shared[0]
              << " shared_withheld=" << summary->shared[1]
              << " shared_conflicting=" << summary->shared[2]
              << " reference_only_retained=" << summary->reference_only[0]
              << " reference_only_withheld=" << summary->reference_only[1]
              << " reference_only_conflicting=" << summary->reference_only[2]
              << " production_only_mapped=" << summary->production_only_mapped
              << " production_only_unmapped=" << summary->production_only_unmapped << '\n';
    constexpr std::array<std::string_view, 6> reference_buckets{
        "shared_retained", "shared_withheld", "shared_conflicting",
        "reference_only_retained", "reference_only_withheld", "reference_only_conflicting"};
    for (std::size_t bucket = 0u; bucket < reference_buckets.size(); ++bucket)
    {
        for (std::size_t index = 0u; index < reference_evidence_names.size(); ++index)
        {
            std::cout << (index == 0u ? "" : " ") << reference_buckets[bucket]
                      << "_reference_" << reference_evidence_names[index]
                      << '=' << reference_evidence->evidence[bucket][index];
        }
        std::cout << '\n';
    }
    if (classified)
    {
        constexpr std::array<std::string_view, 5> buckets{
            "shared_retained", "shared_withheld", "shared_conflicting",
            "production_only_mapped", "production_only_unmapped"};
        for (std::size_t bucket = 0u; bucket < buckets.size(); ++bucket)
        {
            std::cout << buckets[bucket] << "_multiple_sources="
                      << classified->multiple_sources[bucket];
            for (std::size_t index = 0u; index < source_names.size(); ++index)
            {
                std::cout << ' ' << buckets[bucket] << '_' << source_names[index]
                          << '=' << classified->sources[bucket][index];
            }
            std::cout << '\n';
        }
    }
    return 0;
}
}
