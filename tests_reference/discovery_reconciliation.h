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

inline int run(const char* elf_path, const char* entry_path)
{
    const auto bytes = read_bytes(elf_path, max_input);
    const auto list = read_bytes(entry_path, max_list);
    if (!bytes || !list)
    {
        std::cerr << "Cannot read bounded reconciliation inputs\n";
        return 1;
    }
    const auto file = ee_reference::elf::c_file::open(*bytes);
    const auto entries = parse_entries(std::string_view(
        list->empty() ? "" : reinterpret_cast<const char*>(list->data()), list->size()));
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
    return 0;
}
}
