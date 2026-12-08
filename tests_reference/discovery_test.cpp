#include <ee_reference/discovery.hpp>
#include "ee_decoder.h"
#include "elf_loader.h"
#include "function_analyzer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <vector>

namespace
{
namespace reference = ee_reference::analysis;
using t_image = std::array<std::uint8_t, 1024>;
constexpr std::uint32_t code_offset = 0x100u;
constexpr std::uint32_t strings_offset = 0x180u;
constexpr std::uint32_t symbols_offset = 0x1a0u;
constexpr std::uint32_t sections_offset = 0x240u;
constexpr std::uint32_t code_size = 0x60u;

void put(t_image& bytes, std::size_t at, std::uint32_t value, unsigned width = 4u)
{
    for (unsigned index = 0u; index < width; ++index)
    {
        bytes[at + index] = static_cast<std::uint8_t>(value >> (index * 8u));
    }
}

t_image make_image(std::uint32_t base, std::uint16_t section_stride, std::uint32_t symbol_stride)
{
    t_image bytes{};
    bytes[0] = 0x7fu;
    bytes[1] = 'E';
    bytes[2] = 'L';
    bytes[3] = 'F';
    bytes[4] = 1u;
    bytes[5] = 1u;
    bytes[6] = 1u;
    put(bytes, 16u, 2u, 2u);
    put(bytes, 18u, 8u, 2u);
    put(bytes, 20u, 1u);
    put(bytes, 24u, base);
    put(bytes, 28u, 52u);
    put(bytes, 32u, sections_offset);
    put(bytes, 36u, 0x00920000u);
    put(bytes, 40u, 52u, 2u);
    put(bytes, 42u, 32u, 2u);
    put(bytes, 44u, 1u, 2u);
    put(bytes, 46u, section_stride, 2u);
    put(bytes, 48u, 4u, 2u);
    put(bytes, 52u, 1u);
    put(bytes, 56u, code_offset);
    put(bytes, 60u, base);
    put(bytes, 64u, base);
    put(bytes, 68u, code_size);
    put(bytes, 72u, code_size);
    put(bytes, 76u, 5u);
    put(bytes, 80u, 4u);

    const auto section = [&](unsigned index, std::uint32_t type, std::uint32_t flags,
        std::uint32_t address, std::uint32_t offset, std::uint32_t size,
        std::uint32_t link, std::uint32_t stride)
    {
        const auto at = sections_offset + index * static_cast<std::size_t>(section_stride);
        put(bytes, at + 4u, type);
        put(bytes, at + 8u, flags);
        put(bytes, at + 12u, address);
        put(bytes, at + 16u, offset);
        put(bytes, at + 20u, size);
        put(bytes, at + 24u, link);
        put(bytes, at + 32u, 4u);
        put(bytes, at + 36u, stride);
    };
    section(1u, 1u, 6u, base, code_offset, code_size, 0u, 0u);
    constexpr std::array<std::uint8_t, 7> names{0u, 'f', 0u, 'a', 'l', 't', 0u};
    for (std::size_t index = 0u; index < names.size(); ++index)
    {
        bytes[strings_offset + index] = names[index];
    }
    section(2u, 3u, 0u, 0u, strings_offset, static_cast<std::uint32_t>(names.size()), 0u, 0u);
    section(3u, 2u, 0u, 0u, symbols_offset, 3u * symbol_stride, 2u, symbol_stride);
    put(bytes, sections_offset + 3u * section_stride + 28u, 1u);
    for (unsigned index = 1u; index < 3u; ++index)
    {
        const auto at = symbols_offset + index * symbol_stride;
        put(bytes, at, index == 1u ? 1u : 3u);
        put(bytes, at + 4u, base + 0x20u);
        put(bytes, at + 8u, index == 1u ? 12u : 0u);
        bytes[at + 12u] = 0x12u;
        put(bytes, at + 14u, 1u, 2u);
    }
    const auto jal = [](std::uint32_t address)
    {
        return 0x0c000000u | ((address >> 2u) & 0x03ffffffu);
    };
    put(bytes, code_offset, jal(base + 0x20u));
    put(bytes, code_offset + 8u, jal(base + 0x40u));
    put(bytes, code_offset + 16u, 0x03e00008u);
    put(bytes, code_offset + 0x20u, 0x24820001u);
    put(bytes, code_offset + 0x24u, 0x03e00008u);
    put(bytes, code_offset + 0x40u, 0x24820002u);
    put(bytes, code_offset + 0x44u, 0x03e00008u);
    return bytes;
}

bool compare(std::uint32_t base, std::uint16_t section_stride, std::uint32_t symbol_stride)
{
    const auto bytes = make_image(base, section_stride, symbol_stride);
    const auto file = ee_reference::elf::c_file::open(bytes);
    ee::elf_loader loader;
    if (!file || !loader.load_buffer(bytes.data(), bytes.size()))
    {
        return false;
    }
    const auto evidence = reference::discover_entries(*file, true);
    if (!evidence || evidence->entries.size() != 5u ||
        evidence->rejected_entries != 0u || evidence->rejected_calls != 0u ||
        evidence->words_examined != code_size / 4u || evidence->symbols_examined != 3u)
    {
        return false;
    }

    // Build production decoded observations; keep reference aliases and
    // call sites distinct instead of promoting hints into ownership.
    std::map<std::uint32_t, ee::s_ee_instruction> decoded;
    std::set<std::pair<std::uint32_t, std::uint32_t>> actual_calls;
    for (std::uint32_t offset = 0u; offset < code_size; offset += 4u)
    {
        std::uint32_t word = 0u;
        if (!loader.read32_at(base + offset, &word))
        {
            return false;
        }
        const auto ins = ee::decode(base + offset, word);
        decoded.emplace(ins.pc, ins);
        if (ins.opcode == ee::e_ee_opcode::OP_JAL)
        {
            actual_calls.emplace(ins.pc, ins.jump_target);
        }
    }
    std::set<std::pair<std::uint32_t, std::uint32_t>> reference_calls;
    std::set<std::uint32_t> reference_entries;
    std::size_t aliases = 0u;
    for (const auto& entry : evidence->entries)
    {
        reference_entries.insert(entry.address);
        if (entry.evidence == reference::e_entry_evidence::elf_entry)
        {
            if (entry.address != loader.entry_point())
            {
                return false;
            }
        }
        else if (entry.evidence == reference::e_entry_evidence::elf_function_symbol)
        {
            bool matched = false;
            for (const auto& symbol : loader.symbols())
            {
                matched = matched || (symbol.is_function && !symbol.is_undefined &&
                    symbol.value == entry.address && symbol.name == entry.name &&
                    symbol.size == entry.size.value_or(0u));
            }
            if (!matched)
            {
                return false;
            }
            ++aliases;
        }
        else if (entry.evidence == reference::e_entry_evidence::direct_jal)
        {
            if (!entry.source_pc || !entry.source_word ||
                decoded.at(*entry.source_pc).opcode_word != *entry.source_word)
            {
                return false;
            }
            reference_calls.emplace(*entry.source_pc, entry.address);
        }
    }
    const std::set<std::uint32_t> expected_entries{base, base + 0x20u, base + 0x40u};
    if (aliases != 2u || actual_calls != reference_calls || actual_calls.size() != 2u ||
        reference_entries != expected_entries)
    {
        return false;
    }

    // Only explicitly supplied synthetic seeds: this is CFG ownership
    // verification, not a claim that the production entry finder ran.
    const std::vector<std::uint32_t> seeds(expected_entries.begin(), expected_entries.end());
    ee::function_analyzer analyzer;
    const auto functions = analyzer.analyze(decoded, seeds, seeds);
    if (functions.size() != seeds.size())
    {
        return false;
    }
    for (std::size_t index = 0u; index < seeds.size(); ++index)
    {
        std::set<std::uint32_t> actual_pcs;
        const auto count = index == 0u ? 6u : 3u;
        std::set<std::uint32_t> expected_pcs;
        for (unsigned word = 0u; word < count; ++word)
        {
            expected_pcs.insert(seeds[index] + word * 4u);
        }
        for (const auto& block : functions[index].blocks)
        {
            for (const auto pc : block.insn_indices)
            {
                actual_pcs.insert(static_cast<std::uint32_t>(pc));
            }
        }
        if (functions[index].entry_pc != seeds[index] || actual_pcs != expected_pcs)
        {
            return false;
        }
    }
    return true;
}
}

int main()
{
    std::size_t cases = 0u;
    std::size_t failures = 0u;
    for (const auto base : {0x00100000u, 0x80100000u})
    {
        for (const auto section_stride : {std::uint16_t{40u}, std::uint16_t{48u}})
        {
            for (const auto symbol_stride : {16u, 20u})
            {
                const bool passed = compare(base, section_stride, symbol_stride);
                ++cases;
                failures += passed ? 0u : 1u;
                std::cout << "Discovery base=" << base << " shstride=" << section_stride
                          << " symstride=" << symbol_stride << " passed=" << passed << '\n';
            }
        }
    }
    std::cout << "Discovery seed/CFG cases=" << cases << " failures=" << failures << '\n';
    return failures == 0u ? 0 : 1;
}
