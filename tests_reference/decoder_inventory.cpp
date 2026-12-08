#include <ee_reference/reference.hpp>
#include "ee_decoder.h"
#include "decoder_identity.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string_view>

namespace
{
namespace reference = ee_reference;

constexpr std::string_view production_status(ee::e_ee_valid status)
{
    switch (status)
    {
    case ee::e_ee_valid::VALID: return "valid";
    case ee::e_ee_valid::UNSUPPORTED: return "unsupported";
    case ee::e_ee_valid::INVALID: return "invalid";
    }
    return "unexpected";
}

constexpr std::string_view reference_status(reference::e_selector_status status)
{
    switch (status)
    {
    case reference::e_selector_status::recognized: return "recognized";
    case reference::e_selector_status::outside_observed_support: return "outside_observed_support";
    case reference::e_selector_status::unknown: return "unknown";
    case reference::e_selector_status::literal: return "literal";
    }
    return "unexpected";
}

bool fields_equal(const ee::s_ee_instruction& decoded, std::uint32_t pc, std::uint32_t word)
{
    return decoded.pc == pc && decoded.opcode_word == word &&
           decoded.rs == reference::extract_bits(word, {21, 5}) &&
           decoded.rt == reference::extract_bits(word, {16, 5}) &&
           decoded.rd == reference::extract_bits(word, {11, 5}) &&
           decoded.sa == reference::extract_bits(word, {6, 5}) &&
           decoded.funct == reference::extract_bits(word, {0, 6}) &&
           decoded.uimmediate == reference::extract_bits(word, {0, 16}) &&
           decoded.immediate == reference::sign_extend(word, 16);
}

bool targets_equal(const reference::s_decoded& expected, const ee::s_ee_instruction& actual,
                   std::uint32_t pc, std::uint32_t word)
{
    // Only compare targets the production decoder declares as direct.
    // Restrict this first pass to unambiguous primary J/JAL and branch opcodes.
    if (expected.instruction == nullptr || actual.valid != ee::e_ee_valid::VALID)
    {
        return true;
    }
    const auto primary = word >> 26;
    if (primary == 2 || primary == 3)
    {
        return actual.jump_target == reference::ee_jump_target(pc, word) && actual.has_delay_slot;
    }
    if ((primary >= 4 && primary <= 7) || (primary >= 20 && primary <= 23))
    {
        return static_cast<std::uint32_t>(actual.branch_target) == reference::ee_branch_target(pc, word) &&
               actual.has_delay_slot;
    }
    return true;
}

std::set<std::uint32_t> make_samples(std::size_t& leaves)
{
    std::set<std::uint32_t> words;
    constexpr std::array<std::uint32_t, 7> patterns{
        0u, 0xffffffffu, 0x55555555u, 0xaaaaaaaau,
        0x01234567u, 0x00008000u, 0x00007fffu
    };
    for (const auto& instruction : reference::all_instructions())
    {
        if (instruction.domain != reference::e_domain::r5900 &&
            instruction.domain != reference::e_domain::cop2_macro)
        {
            continue;
        }
        ++leaves;
        for (const auto pattern : patterns)
        {
            words.insert(instruction.value | (pattern & ~instruction.mask));
        }
        for (unsigned bit = 0; bit < 32; ++bit)
        {
            const std::uint32_t mask = std::uint32_t{1} << bit;
            // Exercise each variable and fixed selector bit in isolation.
            words.insert(instruction.value ^ mask);
        }
    }
    // Cover every primary selector, including those absent from the inventory.
    for (std::uint32_t primary = 0; primary < 64; ++primary)
    {
        for (const auto pattern : patterns)
        {
            words.insert((primary << 26) | (pattern & 0x03ffffffu));
        }
    }
    return words;
}
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::cerr << "Usage: ee_reference_decoder_inventory REPORT.tsv\n";
        return 2;
    }
    std::ofstream report(argv[1], std::ios::binary | std::ios::trunc);
    if (!report)
    {
        return 2;
    }
    if (!decoder_identity::check_grouped_identities())
    {
        std::cerr << "Grouped decoder identity fixture failed\n";
        return 1;
    }
    report << "word_hex\tpc_hex\treference_identity\treference_name\treference_status\tproduction_mnemonic\tproduction_status\tfields_equal\ttargets_equal\tproduction_grouped_name\tname_observation\n";
    std::size_t leaves = 0;
    const auto words = make_samples(leaves);
    constexpr std::array<std::uint32_t, 4> pcs{0x00100000u, 0x0ffffffcu, 0x7ffffffcu, 0xfffffffcu};
    std::map<std::pair<std::string_view, std::string_view>, std::size_t> counts;
    std::size_t field_mismatches = 0;
    std::size_t target_mismatches = 0;
    std::size_t name_differences = 0;
    std::map<std::string_view, std::size_t> name_counts;
    for (const auto word : words)
    {
        const auto expected = reference::decode_ee(word);
        const auto expected_name = expected.instruction != nullptr ? expected.instruction->name : std::string_view{};
        const auto identity = expected.instruction != nullptr ? expected.instruction->identity : std::string_view{};
        for (const auto pc : pcs)
        {
            const auto actual = ee::decode(pc, word);
            const auto actual_status = production_status(actual.valid);
            const auto expected_status = reference_status(expected.status);
            const auto mapped_name = decoder_identity::grouped_name(actual);
            std::string_view name_observation = "unresolved_name_difference";
            if (expected.instruction == nullptr)
            {
                name_observation = "no_reference_selector";
            }
            else if (actual.valid == ee::e_ee_valid::INVALID)
            {
                name_observation = "production_invalid";
            }
            else if (!mapped_name.empty() && mapped_name == expected_name)
            {
                name_observation = "mapped_group_name_agrees";
            }
            else if (mapped_name.empty() && expected_name == actual.mnemonic)
            {
                name_observation = "display_name_agrees";
            }
            ++name_counts[name_observation];
            const bool fields = fields_equal(actual, pc, word);
            const bool targets = targets_equal(expected, actual, pc, word);
            ++counts[{expected_status, actual_status}];
            field_mismatches += fields ? 0u : 1u;
            target_mismatches += targets ? 0u : 1u;
            name_differences += expected.instruction != nullptr && expected_name != actual.mnemonic ? 1u : 0u;
            report << std::hex << word << '\t' << pc << std::dec << '\t'
                   << identity << '\t' << expected_name << '\t' << expected_status << '\t'
                   << actual.mnemonic << '\t' << actual_status << '\t' << fields << '\t' << targets
                   << '\t' << mapped_name << '\t' << name_observation << '\n';
        }
    }
    report.flush();
    std::cout << "Reference EE leaves=" << leaves << " unique_words=" << words.size()
              << " comparisons=" << words.size() * pcs.size() << '\n';
    for (const auto& [key, count] : counts)
    {
        std::cout << key.first << " / " << key.second << ": " << count << '\n';
    }
    for (const auto& [name, count] : name_counts)
    {
        std::cout << name << ": " << count << '\n';
    }
    std::cout << "Mnemonic differences (including grouped names): " << name_differences
              << "\nRaw field mismatches: " << field_mismatches
              << "\nDirect target mismatches: " << target_mismatches << '\n';
    // Status/name differences are inventory evidence, not automatic defects.
    // Raw extraction and the scoped direct target invariant are hard checks.
    const bool passed = report.good() && leaves != 0 && !words.empty() &&
                        field_mismatches == 0 && target_mismatches == 0;
    return passed ? 0 : 1;
}
