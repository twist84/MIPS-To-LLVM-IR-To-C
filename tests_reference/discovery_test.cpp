#include <ee_reference/discovery.hpp>
#include "discovery_reconciliation.h"
#include <ee_reference/entry_patterns.hpp>
#include <ee_reference/ee_flow.hpp>
#include <ee_reference/function_matching.hpp>
#include <ee_reference/pointer_entries.hpp>
#include <ee_reference/loaded_transfers.hpp>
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
enum class e_pattern
{
    frame,
    leaf,
    tail
};

bool compare_pattern(std::uint32_t base, e_pattern pattern, bool alternative)
{
    auto bytes = make_image(base, 40u, 16u);
    for (std::uint32_t offset = 0u; offset < code_size; offset += 4u)
    {
        put(bytes, code_offset + offset, 0u);
    }

    // Keep each shape independent. Stop the code section at the final
    // delay slot (or at the tail stub's two explicitly seeded destinations).
    std::uint32_t extent = 0u;
    std::uint32_t evidence_offset = 0u;
    std::uint32_t owned_words = 0u;
    auto kind = reference::e_entry_evidence::stack_frame;
    std::vector<std::uint32_t> seeds{base};
    if (pattern == e_pattern::frame)
    {
        // 32-byte frame, immediate or deferred RA save, restore and return.
        put(bytes, code_offset, 0x27bdffe0u);
        if (alternative)
        {
            put(bytes, code_offset + 4u, 0xffb00000u);
            put(bytes, code_offset + 8u, 0xffbf0010u);
            put(bytes, code_offset + 12u, 0xdfb00000u);
            put(bytes, code_offset + 16u, 0xdfbf0010u);
            put(bytes, code_offset + 20u, 0x03e00008u);
            put(bytes, code_offset + 24u, 0x27bd0020u);
            evidence_offset = 8u;
            owned_words = 7u;
        }
        else
        {
            put(bytes, code_offset + 4u, 0xffbf0010u);
            put(bytes, code_offset + 8u, 0xdfbf0010u);
            put(bytes, code_offset + 12u, 0x03e00008u);
            put(bytes, code_offset + 16u, 0x27bd0020u);
            evidence_offset = 4u;
            owned_words = 5u;
        }
        extent = owned_words * 4u;
    }
    else if (pattern == e_pattern::leaf)
    {
        kind = reference::e_entry_evidence::leaf_return;
        // Volatile ALU or a non-stack load; the return delay contributes
        // an ordinary result-register write.
        put(bytes, code_offset, alternative ? 0x8c820000u : 0x24820001u);
        put(bytes, code_offset + 4u, 0x03e00008u);
        put(bytes, code_offset + 8u, 0x24420001u);
        evidence_offset = 4u;
        owned_words = 3u;
        extent = 12u;
    }
    else
    {
        kind = reference::e_entry_evidence::tail_stub;
        const std::uint32_t argument = base + 0x20u;
        const std::uint32_t target = base + (alternative ? 0x40u : 0x30u);
        put(bytes, code_offset, 0x3c040010u);
        put(bytes, code_offset + 4u, 0x3c050000u | ((argument + 0x8000u) >> 16u));
        put(bytes, code_offset + 8u, 0x24840000u);
        put(bytes, code_offset + 12u, 0x24a50000u | (argument & 0xffffu));
        put(bytes, code_offset + 16u, 0x24060001u);
        put(bytes, code_offset + 20u, 0x08000000u | ((target >> 2u) & 0x03ffffffu));
        put(bytes, code_offset + 24u, 0x24070002u);
        put(bytes, code_offset + 0x20u, 0x03e00008u);
        put(bytes, code_offset + (target - base), 0x03e00008u);
        seeds.push_back(argument);
        seeds.push_back(target);
        evidence_offset = 20u;
        owned_words = 7u;
        extent = target - base + 8u;
    }

    put(bytes, 68u, extent);
    put(bytes, 72u, extent);
    put(bytes, sections_offset + 40u + 20u, extent);
    // Remove the original fixture's unrelated symbol table; this test is
    // solely about syntactic pattern evidence and explicit-seed ownership.
    put(bytes, 48u, 2u, 2u);
    const auto file = ee_reference::elf::c_file::open(bytes);
    ee::elf_loader loader;
    if (!file || !loader.load_buffer(bytes.data(), bytes.size()))
    {
        return false;
    }
    const auto patterns = reference::discover_entry_patterns(*file);
    if (!patterns || patterns->words_examined != extent / 4u ||
        patterns->rejected_entries != 0u)
    {
        return false;
    }
    std::size_t matched = 0u;
    for (const auto& entry : patterns->entries)
    {
        if (entry.address == base && entry.evidence == kind)
        {
            std::uint32_t word = 0u;
            if (entry.source_pc != base + evidence_offset ||
                !entry.source_word ||
                !loader.read32_at(base + evidence_offset, &word) ||
                word != *entry.source_word)
            {
                return false;
            }
            const auto ins = ee::decode(base + evidence_offset, word);
            if (ins.valid != ee::e_ee_valid::VALID ||
                (pattern == e_pattern::leaf && ins.flow != ee::e_ee_flow::FLOW_RETURN) ||
                (pattern == e_pattern::tail && ins.flow != ee::e_ee_flow::FLOW_JUMP))
            {
                return false;
            }
            ++matched;
        }
    }
    if (matched != 1u)
    {
        return false;
    }

    std::map<std::uint32_t, ee::s_ee_instruction> decoded;
    for (std::uint32_t offset = 0u; offset < extent; offset += 4u)
    {
        std::uint32_t word = 0u;
        if (!loader.read32_at(base + offset, &word))
        {
            return false;
        }
        decoded.emplace(base + offset, ee::decode(base + offset, word));
    }
    ee::function_analyzer analyzer;
    const auto functions = analyzer.analyze(decoded, seeds, seeds);
    if (functions.size() != seeds.size() || functions.front().entry_pc != base)
    {
        return false;
    }
    // Fixture-declared seeds, never automatic adoption of pattern hints.
    std::set<std::uint32_t> actual;
    std::set<std::uint32_t> expected;
    for (const auto& block : functions.front().blocks)
    {
        for (const auto pc : block.insn_indices)
        {
            actual.insert(static_cast<std::uint32_t>(pc));
        }
    }
    for (std::uint32_t index = 0u; index < owned_words; ++index)
    {
        expected.insert(base + index * 4u);
    }
    return actual == expected;
}
bool compare_loaded_pointer(std::uint32_t base, bool writable, bool extended)
{
    constexpr std::uint32_t data_offset = 0x340u;
    const std::uint32_t data_address = base + 0x1000u;
    const std::uint32_t target = base + 0x20u;
    const std::uint32_t other_target = base + 0x40u;
    auto bytes = make_image(base, 40u, 16u);
    // Add a separate file-backed data segment and allocated data section.
    // Keep image observations independent of the constant-read policy.
    put(bytes, 44u, 2u, 2u);
    put(bytes, 84u, 1u);
    put(bytes, 88u, data_offset);
    put(bytes, 92u, data_address);
    put(bytes, 96u, data_address);
    put(bytes, 100u, 16u);
    put(bytes, 104u, 16u);
    put(bytes, 108u, writable ? 6u : 4u);
    put(bytes, 112u, 4u);
    put(bytes, 48u, 5u, 2u);
    constexpr auto data_section = sections_offset + 4u * 40u;
    put(bytes, data_section + 4u, 1u);
    put(bytes, data_section + 8u, writable ? 3u : 2u);
    put(bytes, data_section + 12u, data_address);
    put(bytes, data_section + 16u, data_offset);
    put(bytes, data_section + 20u, 16u);
    put(bytes, data_section + 32u, 4u);
    put(bytes, data_offset, target);
    put(bytes, data_offset + 4u, other_target);
    put(bytes, data_offset + 8u, target);

    for (std::uint32_t offset = 0u; offset < 0x20u; offset += 4u)
    {
        put(bytes, code_offset + offset, 0u);
    }
    // LUI t0, optional ORI t0,t0,0x1000; LW t9,offset(t0);
    // JALR ra,t9; NOP; JR ra; NOP. No guest code is executed.
    put(bytes, code_offset, 0x3c080000u | (data_address >> 16u));
    const std::uint32_t load_offset = extended ? 8u : 4u;
    const std::uint32_t jump_offset = load_offset + 4u;
    if (extended)
    {
        put(bytes, code_offset + 4u, 0x35081000u);
    }
    put(bytes, code_offset + load_offset, extended ? 0x8d190000u : 0x8d191000u);
    put(bytes, code_offset + jump_offset, 0x0320f809u);
    put(bytes, code_offset + jump_offset + 8u, 0x03e00008u);

    const auto file = ee_reference::elf::c_file::open(bytes);
    ee::elf_loader loader;
    if (!file || !loader.load_buffer(bytes.data(), bytes.size()))
    {
        return false;
    }
    const auto pointers = reference::discover_pointer_entries(*file);
    const auto transfer = reference::inspect_loaded_transfer(*file, base);
    if (!pointers || pointers->entries.size() != 3u ||
        pointers->pointer_runs != 1u || pointers->sections_examined != 1u ||
        pointers->words_examined != 4u || !transfer || !transfer->link ||
        transfer->load_pc != base + load_offset ||
        transfer->jump_pc != base + jump_offset ||
        transfer->slot.address != data_address ||
        transfer->slot.entries.size() != 1u)
    {
        return false;
    }
    const auto& slot = transfer->slot.entries.front();
    if (slot.target != target || slot.raw != target ||
        slot.status != reference::e_table_target_status::executable_mapping ||
        transfer->slot.table_program_flags != (writable ? 6u : 4u))
    {
        return false;
    }

    const std::array<std::uint32_t, 3> expected_targets{target, other_target, target};
    for (std::size_t index = 0u; index < expected_targets.size(); ++index)
    {
        const auto& pointer = pointers->entries[index];
        const auto address = data_address + static_cast<std::uint32_t>(index * 4u);
        std::uint32_t value = 0u;
        std::uint32_t word = 0u;
        if (pointer.source_address != address ||
            pointer.run_address != data_address || pointer.run_words != 3u ||
            pointer.target != expected_targets[index] ||
            !loader.read32_at(address, &value) || value != pointer.target ||
            !loader.read32_at(pointer.target, &word) || word != pointer.target_word)
        {
            return false;
        }
    }

    std::uint32_t constant = 0u;
    const bool admitted = loader.read32_const_at(data_address, &constant);
    if (admitted == writable || (admitted && constant != target))
    {
        return false;
    }
    std::map<std::uint32_t, ee::s_ee_instruction> decoded;
    for (std::uint32_t offset = 0u; offset < code_size; offset += 4u)
    {
        std::uint32_t word = 0u;
        if (!loader.read32_at(base + offset, &word))
        {
            return false;
        }
        decoded.emplace(base + offset, ee::decode(base + offset, word));
    }
    const std::vector<std::uint32_t> entries{base, target, other_target};
    std::vector<ee::s_static_jalr_site> audit;
    const auto actual = ee::collect_static_jalr_targets(decoded, {base},
        entries, nullptr, &audit, &loader);
    const std::set<std::uint32_t> expected = writable
        ? std::set<std::uint32_t>{} : std::set<std::uint32_t>{target};
    if (actual != expected)
    {
        return false;
    }
    bool found = false;
    for (const auto& site : audit)
    {
        if (site.m_caller_entry == base && site.m_pc == base + jump_offset)
        {
            if (site.m_source_register != 25u ||
                site.m_source_known == writable ||
                site.m_target_aligned == writable ||
                (!writable && site.m_target != target))
            {
                return false;
            }
            found = true;
        }
    }
    return found;
}
constexpr std::uint32_t table_offset = 0x340u;

void add_table(t_image& bytes, std::uint32_t address, std::uint32_t size, bool writable)
{
    put(bytes, 44u, 2u, 2u);
    put(bytes, 84u, 1u);
    put(bytes, 88u, table_offset);
    put(bytes, 92u, address);
    put(bytes, 96u, address);
    put(bytes, 100u, size);
    put(bytes, 104u, size);
    put(bytes, 108u, writable ? 6u : 4u);
    put(bytes, 112u, 4u);
    put(bytes, 48u, 5u, 2u);
    constexpr auto data_section = sections_offset + 4u * 40u;
    put(bytes, data_section + 4u, 1u);
    put(bytes, data_section + 8u, writable ? 3u : 2u);
    put(bytes, data_section + 12u, address);
    put(bytes, data_section + 16u, table_offset);
    put(bytes, data_section + 20u, size);
    put(bytes, data_section + 32u, 4u);
}

bool compare_pointer_family(std::uint32_t base, std::uint32_t stride, bool writable)
{
    auto bytes = make_image(base, 40u, 16u);
    const std::uint32_t address = base + 0x1000u;
    add_table(bytes, address, 3u * stride, writable);
    const std::array<std::uint32_t, 3> targets{
        base + 0x20u, base + 0x40u, base + 0x20u
    };
    for (std::size_t index = 0u; index < targets.size(); ++index)
    {
        put(bytes, table_offset + index * stride, targets[index]);
    }
    const auto file = ee_reference::elf::c_file::open(bytes);
    ee::elf_loader loader;
    if (!file || !loader.load_buffer(bytes.data(), bytes.size()))
    {
        return false;
    }
    const auto pointers = reference::discover_pointer_entries(*file);
    if (!pointers || pointers->entries.size() != targets.size() ||
        pointers->pointer_runs != 0u || pointers->families.size() != 1u ||
        pointers->words_examined != 3u * stride / 4u)
    {
        return false;
    }
    const auto& family = pointers->families.front();
    if (family.source_section != 4u || family.source_program != 1u ||
        family.first_slot != address || family.first_file_offset != table_offset ||
        family.stride_bytes != stride || family.rows != targets.size())
    {
        return false;
    }
    for (std::size_t index = 0u; index < targets.size(); ++index)
    {
        const auto& entry = pointers->entries[index];
        const auto slot = address + static_cast<std::uint32_t>(index * stride);
        std::uint32_t raw = 0u;
        std::uint32_t target_word = 0u;
        std::uint32_t constant = 0u;
        if (entry.source_address != slot || entry.target != targets[index] ||
            entry.run_address || entry.run_words != 0u ||
            !loader.read32_at(slot, &raw) || raw != entry.target ||
            !loader.read32_at(entry.target, &target_word) || target_word != entry.target_word)
        {
            return false;
        }
        const bool admitted = loader.read32_const_at(slot, &constant);
        if (admitted == writable || (admitted && constant != raw))
        {
            return false;
        }
    }
    return true;
}

bool compare_guarded_table(std::uint32_t base, bool writable, bool post_delay)
{
    auto bytes = make_image(base, 40u, 16u);
    const std::uint32_t address = base + 0x1000u;
    add_table(bytes, address, 12u, writable);
    const std::uint32_t first_target = base + 0x30u;
    const std::uint32_t second_target = base + 0x40u;
    const std::uint32_t fallback = base + 0x50u;
    const std::array<std::uint32_t, 3> targets{first_target, second_target, first_target};
    for (std::size_t index = 0u; index < targets.size(); ++index)
    {
        put(bytes, table_offset + 4u * index, targets[index]);
    }
    for (std::uint32_t offset = 0u; offset < code_size; offset += 4u)
    {
        put(bytes, code_offset + offset, 0u);
    }
    // SLTIU guard, BEQ fallback, scaled index, linked table base,
    // ADDU, LW and JR. The scale can occupy the delay slot or follow it.
    put(bytes, code_offset, 0x2c880003u);
    put(bytes, code_offset + 4u, 0x11000012u);
    const std::uint32_t scale = post_delay ? 12u : 8u;
    put(bytes, code_offset + scale, 0x00044880u);
    put(bytes, code_offset + scale + 4u, 0x3c0a0000u | (address >> 16u));
    put(bytes, code_offset + scale + 8u, 0x012a5821u);
    put(bytes, code_offset + scale + 12u, 0x8d791000u);
    put(bytes, code_offset + scale + 16u, 0x03200008u);
    for (const auto target : {first_target, second_target, fallback})
    {
        put(bytes, code_offset + target - base, 0x03e00008u);
    }
    const auto file = ee_reference::elf::c_file::open(bytes);
    ee::elf_loader loader;
    if (!file || !loader.load_buffer(bytes.data(), bytes.size()))
    {
        return false;
    }
    const auto site = reference::inspect_indexed_switch(*file, base);
    if (!site || site->fallback != fallback || site->jump_pc != base + scale + 16u ||
        site->table.address != address || site->table.entries.size() != targets.size() ||
        site->table.encoding != reference::e_table_encoding::absolute32 ||
        site->table.table_program_flags != (writable ? 6u : 4u))
    {
        return false;
    }
    for (std::size_t index = 0u; index < site->words.size(); ++index)
    {
        std::uint32_t raw = 0u;
        const auto pc = base + static_cast<std::uint32_t>(index * 4u);
        if (!loader.read32_at(pc, &raw) || raw != site->words[index] ||
            ee::decode(pc, raw).valid != ee::e_ee_valid::VALID)
        {
            return false;
        }
    }
    const auto branch = ee::decode(base + 4u, site->words[1]);
    const auto successors = ee::collect_successors(branch);
    if (!successors.contains(fallback) || !successors.contains(base + 8u) ||
        !successors.contains(base + 12u))
    {
        return false;
    }
    for (std::size_t index = 0u; index < targets.size(); ++index)
    {
        const auto& slot = site->table.entries[index];
        std::uint32_t word = 0u;
        std::uint32_t raw = 0u;
        if (slot.status != reference::e_table_target_status::executable_mapping ||
            slot.target != targets[index] ||
            !loader.read32_at(slot.slot_address, &raw) || raw != slot.raw ||
            !loader.read32_at(targets[index], &word) || slot.target_word != word)
        {
            return false;
        }
    }
    // Syntactic guard and mapped table evidence only, not a proved CFG
    // edge set or production switch recognizer acceptance.
    return true;
}
enum class e_target_relation
{
    same_name,
    different_name,
    local
};

t_image make_object(bool alternate, bool explicit_addend, e_target_relation relation,
    bool changed_body)
{
    auto bytes = make_image(0u, 40u, 16u);
    // ET_REL section-relative symbols; no linked program mapping.
    put(bytes, 16u, 1u, 2u);
    put(bytes, 28u, 0u);
    put(bytes, 42u, 0u, 2u);
    put(bytes, 44u, 0u, 2u);
    put(bytes, 48u, 5u, 2u);
    put(bytes, sections_offset + 40u + 20u, 24u);
    put(bytes, sections_offset + 80u + 20u, 9u);
    bytes[strings_offset + 7u] = relation == e_target_relation::different_name ? 'b' : 'a';
    bytes[strings_offset + 8u] = 0u;
    put(bytes, sections_offset + 120u + 20u, 64u);
    for (unsigned index = 1u; index < 3u; ++index)
    {
        const auto at = symbols_offset + index * 16u;
        put(bytes, at + 4u, 0u);
        put(bytes, at + 8u, 24u);
    }
    const auto external = symbols_offset + 48u;
    put(bytes, external, 7u);
    bytes[external + 12u] = relation == e_target_relation::local ? 0x00u : 0x10u;
    put(bytes, external + 14u, relation == e_target_relation::local ? 1u : 0u, 2u);

    const std::array<std::uint32_t, 6> words{
        alternate ? 0x3c081234u : 0x3c080010u,
        alternate ? 0x25085678u : 0x25080020u,
        alternate ? 0x0c001234u : 0x0c000040u,
        changed_body ? 0x24020002u : 0x24020001u,
        0x03e00008u, 0u
    };
    for (std::size_t index = 0u; index < words.size(); ++index)
    {
        put(bytes, code_offset + index * 4u, words[index]);
    }
    constexpr auto rel_section = sections_offset + 160u;
    const std::uint32_t stride = explicit_addend ? 12u : 8u;
    put(bytes, rel_section + 4u, explicit_addend ? 4u : 9u);
    put(bytes, rel_section + 16u, table_offset);
    put(bytes, rel_section + 20u, 3u * stride);
    put(bytes, rel_section + 24u, 3u);
    put(bytes, rel_section + 28u, 1u);
    put(bytes, rel_section + 32u, 4u);
    put(bytes, rel_section + 36u, stride);
    constexpr std::array<std::uint32_t, 3> kinds{5u, 6u, 4u};
    for (std::size_t index = 0u; index < kinds.size(); ++index)
    {
        const auto at = table_offset + index * stride;
        put(bytes, at, static_cast<std::uint32_t>(index * 4u));
        put(bytes, at + 4u, 0x300u | kinds[index]);
        if (explicit_addend)
        {
            put(bytes, at + 8u, alternate ? 4u : 0u);
        }
    }
    return bytes;
}

bool check_fingerprint_decoder(const reference::s_function_fingerprint& fingerprint)
{
    constexpr std::array<std::uint32_t, 6> masks{0xffffu, 0xffffu, 0x03ffffffu, 0u, 0u, 0u};
    if (fingerprint.words.size() != masks.size())
    {
        return false;
    }
    for (std::size_t index = 0u; index < masks.size(); ++index)
    {
        const auto& word = fingerprint.words[index];
        const auto pc = 0x00100000u + static_cast<std::uint32_t>(index * 4u);
        const auto raw = ee::decode(pc, word.raw);
        const auto normalized = ee::decode(pc, word.normalized);
        if (word.mask != masks[index] || word.normalized != (word.raw & ~masks[index]) ||
            word.relocation.has_value() != (masks[index] != 0u) ||
            raw.valid != ee::e_ee_valid::VALID || normalized.valid != ee::e_ee_valid::VALID ||
            raw.opcode != normalized.opcode || raw.flow != normalized.flow ||
            raw.has_delay_slot != normalized.has_delay_slot)
        {
            return false;
        }
        if (index < 2u && (raw.rs != normalized.rs || raw.rt != normalized.rt))
        {
            return false;
        }
    }
    return true;
}

bool compare_object_pair(bool explicit_addend, e_target_relation relation, bool changed_body)
{
    const auto left_bytes = make_object(false, explicit_addend, e_target_relation::same_name, false);
    const auto right_bytes = make_object(true, explicit_addend, relation, changed_body);
    const auto left = ee_reference::elf::c_file::open(left_bytes);
    const auto right = ee_reference::elf::c_file::open(right_bytes);
    if (!left || !right)
    {
        return false;
    }
    const auto matches = reference::match_declared_functions(*left, *right);
    if (!matches || matches->left.functions.size() != 2u ||
        matches->right.functions.size() != 2u ||
        matches->left.symbols.relations.size() != 1u ||
        matches->right.symbols.relations.size() != 1u)
    {
        return false;
    }
    for (const auto* side : {&matches->left, &matches->right})
    {
        if (side->symbols.relations.front().kind != reference::e_symbol_range_relation::same_range)
        {
            return false;
        }
        for (const auto& fn : side->functions)
        {
            if (!fn.fingerprint || fn.error || !check_fingerprint_decoder(*fn.fingerprint))
            {
                return false;
            }
        }
    }
    if (changed_body)
    {
        return matches->matches.empty() && matches->candidate_pairs == 0u;
    }
    const auto expected = relation == e_target_relation::same_name
        ? reference::e_target_evidence::matching_external_names
        : relation == e_target_relation::different_name
            ? reference::e_target_evidence::differing_external_names
            : reference::e_target_evidence::unresolved;
    if (matches->matches.size() != 4u || matches->candidate_pairs != 4u)
    {
        return false;
    }
    for (const auto& row : matches->matches)
    {
        if (row.same_raw_words || row.targets.evidence != expected ||
            row.targets.different_explicit_addends != (explicit_addend ? 3u : 0u) ||
            row.targets.implicit_fields_differ != (explicit_addend ? 0u : 3u) ||
            row.targets.mixed_addend_forms != 0u)
        {
            return false;
        }
    }
    return true;
}
enum class e_linked_variant
{
    relocated,
    literal,
    delay
};

struct s_linked_observation
{
    std::vector<std::uint32_t> raw;
    std::vector<std::uint32_t> shape;
    std::vector<std::uint32_t> calls;
};

std::optional<s_linked_observation> observe_linked(std::uint32_t base,
    std::uint32_t target_offset, e_linked_variant variant)
{
    auto bytes = make_image(base, 40u, 16u);
    for (std::uint32_t offset = 0u; offset < code_size; offset += 4u)
    {
        put(bytes, code_offset + offset, 0u);
    }
    const auto target = base + target_offset;
    put(bytes, code_offset, 0x0c000000u | ((target >> 2u) & 0x03ffffffu));
    put(bytes, code_offset + 4u,
        variant == e_linked_variant::delay ? 0x24840002u : 0x24840001u);
    put(bytes, code_offset + 8u,
        variant == e_linked_variant::literal ? 0x24020002u : 0x24020001u);
    put(bytes, code_offset + 12u, 0x03e00008u);
    put(bytes, code_offset + target_offset, 0x03e00008u);

    const auto file = ee_reference::elf::c_file::open(bytes);
    ee::elf_loader loader;
    if (!file || !loader.load_buffer(bytes.data(), bytes.size()))
    {
        return std::nullopt;
    }
    const auto flow = reference::inspect_ee_elf_flow(*file, base, {}, 256u,
        16000000u, reference::e_ee_flow_policy::intraprocedural_candidates);
    if (!flow || flow->nodes.size() != 3u)
    {
        return std::nullopt;
    }
    std::map<std::uint32_t, ee::s_ee_instruction> decoded;
    for (std::uint32_t offset = 0u; offset < code_size; offset += 4u)
    {
        std::uint32_t word = 0u;
        if (!loader.read32_at(base + offset, &word))
        {
            return std::nullopt;
        }
        decoded.emplace(base + offset, ee::decode(base + offset, word));
    }
    const std::vector<std::uint32_t> seeds{base, target};
    ee::function_analyzer analyzer;
    const auto functions = analyzer.analyze(decoded, seeds, seeds);
    if (functions.size() != seeds.size() || functions.front().entry_pc != base)
    {
        return std::nullopt;
    }
    std::set<std::uint32_t> production_pcs;
    for (const auto& block : functions.front().blocks)
    {
        for (const auto pc : block.insn_indices)
        {
            production_pcs.insert(static_cast<std::uint32_t>(pc));
        }
    }
    s_linked_observation result;
    std::set<std::uint32_t> reference_pcs;
    std::map<std::uint32_t, std::uint32_t> ordinals;
    for (std::size_t index = 0u; index < flow->nodes.size(); ++index)
    {
        ordinals.emplace(flow->nodes[index].pc, static_cast<std::uint32_t>(index));
    }
    for (const auto& node : flow->nodes)
    {
        if (!node.word || !decoded.contains(node.pc))
        {
            return std::nullopt;
        }
        const auto& ins = decoded.at(node.pc);
        if (ins.valid != ee::e_ee_valid::VALID || ins.opcode_word != *node.word)
        {
            return std::nullopt;
        }
        reference_pcs.insert(node.pc);
        result.raw.push_back(*node.word);
        const auto op = *node.word >> 26u;
        result.shape.push_back((op == 2u || op == 3u)
            ? *node.word & 0xfc000000u : *node.word);
        result.shape.push_back(static_cast<std::uint32_t>(node.boundary));
        result.shape.push_back(node.delay_word.has_value() ? 1u : 0u);
        if (node.delay_word)
        {
            if (!node.delay_pc || !decoded.contains(*node.delay_pc) ||
                decoded.at(*node.delay_pc).opcode_word != *node.delay_word)
            {
                return std::nullopt;
            }
            reference_pcs.insert(*node.delay_pc);
            result.raw.push_back(*node.delay_word);
            result.shape.push_back(*node.delay_word);
        }
        result.shape.push_back(static_cast<std::uint32_t>(node.successors.size()));
        const auto successors = ee::collect_successors(ins);
        for (const auto& edge : node.successors)
        {
            if (!successors.contains(edge.target))
            {
                return std::nullopt;
            }
            result.shape.push_back(static_cast<std::uint32_t>(edge.kind));
            result.shape.push_back(edge.executes_delay ? 1u : 0u);
            if (edge.kind == reference::e_ee_edge::call_target)
            {
                result.shape.push_back(0xffffffffu);
                result.calls.push_back(edge.target);
            }
            else
            {
                if (!ordinals.contains(edge.target))
                {
                    return std::nullopt;
                }
                result.shape.push_back(ordinals.at(edge.target));
            }
        }
    }
    const std::set<std::uint32_t> expected_pcs{
        base, base + 4u, base + 8u, base + 12u, base + 16u
    };
    if (reference_pcs != expected_pcs || production_pcs != expected_pcs ||
        result.calls != std::vector<std::uint32_t>{target})
    {
        return std::nullopt;
    }
    return result;
}

bool compare_linked_pair(std::uint32_t base, bool moved_target, e_linked_variant variant)
{
    const auto left = observe_linked(base, 0x20u, e_linked_variant::relocated);
    const auto right = observe_linked(base + 0x10000u,
        moved_target ? 0x40u : 0x20u, variant);
    if (!left || !right || left->raw == right->raw || left->calls == right->calls)
    {
        return false;
    }
    // Full-vector comparison, preserving literal and delay words.
    // Equal shape is evidence, never a semantic or exclusive match.
    return (left->shape == right->shape) == (variant == e_linked_variant::relocated);
}
enum class e_context_mode
{
    distinct_anchors,
    duplicate_anchors,
    partial_anchors
};

using t_shape = std::vector<std::uint32_t>;
using t_context = std::vector<std::pair<std::size_t, std::size_t>>;

struct s_context_image
{
    std::map<std::uint32_t, s_linked_observation> observations;
    std::array<std::uint32_t, 2> leaves;
};

std::optional<s_context_image> observe_context_image(std::uint32_t base,
    bool right, bool swapped, e_context_mode mode)
{
    auto bytes = make_image(base, 40u, 16u);
    for (std::uint32_t offset = 0u; offset < code_size; offset += 4u)
    {
        put(bytes, code_offset + offset, 0u);
    }
    const std::array<std::uint32_t, 2> leaves{base + 0x40u, base + 0x50u};
    for (unsigned index = 0u; index < 2u; ++index)
    {
        const auto caller = index * 0x20u;
        const auto target = leaves[swapped ? 1u - index : index];
        const auto literal = index == 0u || mode == e_context_mode::duplicate_anchors
            ? 1u : (right && mode == e_context_mode::partial_anchors ? 3u : 2u);
        put(bytes, code_offset + caller,
            0x0c000000u | ((target >> 2u) & 0x03ffffffu));
        put(bytes, code_offset + caller + 8u, 0x24020000u | literal);
        put(bytes, code_offset + caller + 12u, 0x03e00008u);
        put(bytes, code_offset + leaves[index] - base, 0x24820001u);
        put(bytes, code_offset + leaves[index] - base + 4u, 0x03e00008u);
    }
    const auto file = ee_reference::elf::c_file::open(bytes);
    ee::elf_loader loader;
    if (!file || !loader.load_buffer(bytes.data(), bytes.size()))
    {
        return std::nullopt;
    }
    std::map<std::uint32_t, ee::s_ee_instruction> decoded;
    for (std::uint32_t offset = 0u; offset < code_size; offset += 4u)
    {
        std::uint32_t word = 0u;
        if (!loader.read32_at(base + offset, &word))
        {
            return std::nullopt;
        }
        decoded.emplace(base + offset, ee::decode(base + offset, word));
    }
    const std::vector<std::uint32_t> seeds{base, base + 0x20u, leaves[0], leaves[1]};
    ee::function_analyzer analyzer;
    const auto functions = analyzer.analyze(decoded, seeds, seeds);
    if (functions.size() != seeds.size())
    {
        return std::nullopt;
    }

    s_context_image result{{}, leaves};
    for (std::size_t index = 0u; index < seeds.size(); ++index)
    {
        const auto entry = seeds[index];
        const auto flow = reference::inspect_ee_elf_flow(*file, entry, {}, 256u,
            16000000u, reference::e_ee_flow_policy::intraprocedural_candidates);
        if (!flow || functions[index].entry_pc != entry)
        {
            return std::nullopt;
        }
        s_linked_observation observation;
        std::set<std::uint32_t> reference_pcs;
        std::set<std::uint32_t> production_pcs;
        std::map<std::uint32_t, std::uint32_t> ordinals;
        for (std::size_t node_index = 0u; node_index < flow->nodes.size(); ++node_index)
        {
            ordinals.emplace(flow->nodes[node_index].pc, static_cast<std::uint32_t>(node_index));
        }
        for (const auto& node : flow->nodes)
        {
            if (!node.word || !decoded.contains(node.pc))
            {
                return std::nullopt;
            }
            const auto& ins = decoded.at(node.pc);
            if (ins.valid != ee::e_ee_valid::VALID || ins.opcode_word != *node.word)
            {
                return std::nullopt;
            }
            reference_pcs.insert(node.pc);
            observation.raw.push_back(*node.word);
            const auto op = *node.word >> 26u;
            observation.shape.push_back((op == 2u || op == 3u)
                ? *node.word & 0xfc000000u : *node.word);
            observation.shape.push_back(static_cast<std::uint32_t>(node.boundary));
            observation.shape.push_back(node.delay_word.has_value() ? 1u : 0u);
            if (node.delay_word)
            {
                if (!node.delay_pc || !decoded.contains(*node.delay_pc) ||
                    decoded.at(*node.delay_pc).opcode_word != *node.delay_word)
                {
                    return std::nullopt;
                }
                reference_pcs.insert(*node.delay_pc);
                observation.raw.push_back(*node.delay_word);
                observation.shape.push_back(*node.delay_word);
            }
            observation.shape.push_back(static_cast<std::uint32_t>(node.successors.size()));
            const auto successors = ee::collect_successors(ins);
            for (const auto& edge : node.successors)
            {
                if (!successors.contains(edge.target))
                {
                    return std::nullopt;
                }
                observation.shape.push_back(static_cast<std::uint32_t>(edge.kind));
                observation.shape.push_back(edge.executes_delay ? 1u : 0u);
                if (edge.kind == reference::e_ee_edge::call_target)
                {
                    observation.shape.push_back(0xffffffffu);
                    observation.calls.push_back(edge.target);
                }
                else
                {
                    if (!ordinals.contains(edge.target))
                    {
                        return std::nullopt;
                    }
                    observation.shape.push_back(ordinals.at(edge.target));
                }
            }
        }
        for (const auto& block : functions[index].blocks)
        {
            for (const auto pc : block.insn_indices)
            {
                production_pcs.insert(static_cast<std::uint32_t>(pc));
            }
        }
        std::set<std::uint32_t> expected;
        for (unsigned word = 0u; word < (index < 2u ? 5u : 3u); ++word)
        {
            expected.insert(entry + 4u * word);
        }
        if (reference_pcs != expected || production_pcs != expected)
        {
            return std::nullopt;
        }
        if (index < 2u)
        {
            const auto target = leaves[swapped ? 1u - index : index];
            if (observation.calls != std::vector<std::uint32_t>{target})
            {
                return std::nullopt;
            }
        }
        else if (!observation.calls.empty())
        {
            return std::nullopt;
        }
        result.observations.emplace(entry, std::move(observation));
    }
    return result;
}

bool compare_call_context(std::uint32_t base, bool swapped, e_context_mode mode)
{
    const auto left = observe_context_image(base, false, false, mode);
    const auto right = observe_context_image(base + 0x10000u, true, swapped, mode);
    if (!left || !right)
    {
        return false;
    }
    // Keep every member in each full-vector shape group. Anchor identities
    // are fixed before context refinement and never promoted transitively.
    using t_groups = std::map<t_shape, std::array<std::vector<std::uint32_t>, 2>>;
    t_groups groups;
    const std::array<const s_context_image*, 2> images{&*left, &*right};
    for (std::size_t image = 0u; image < images.size(); ++image)
    {
        for (const auto& [entry, observation] : images[image]->observations)
        {
            groups[observation.shape][image].push_back(entry);
        }
    }
    const auto& leaf_shape = left->observations.at(left->leaves[0]).shape;
    const auto& duplicate_group = groups.at(leaf_shape);
    if (duplicate_group[0].size() != 2u || duplicate_group[1].size() != 2u)
    {
        return false;
    }
    std::array<std::map<std::uint32_t, t_context>, 2> incoming;
    std::size_t anchor_count = 0u;
    std::size_t group_id = 0u;
    for (const auto& [shape, members] : groups)
    {
        (void)shape;
        if (members[0].size() == 1u && members[1].size() == 1u &&
            left->observations.at(members[0][0]).raw.size() >= 4u &&
            right->observations.at(members[1][0]).raw.size() >= 4u)
        {
            ++anchor_count;
            for (std::size_t image = 0u; image < images.size(); ++image)
            {
                const auto& calls = images[image]->observations.at(members[image][0]).calls;
                for (std::size_t ordinal = 0u; ordinal < calls.size(); ++ordinal)
                {
                    incoming[image][calls[ordinal]].emplace_back(group_id, ordinal);
                }
            }
        }
        ++group_id;
    }
    using t_partitions = std::map<t_context, std::array<std::vector<std::uint32_t>, 2>>;
    t_partitions partitions;
    for (std::size_t image = 0u; image < images.size(); ++image)
    {
        for (const auto entry : duplicate_group[image])
        {
            const auto found = incoming[image].find(entry);
            if (found != incoming[image].end() && !found->second.empty())
            {
                partitions[found->second][image].push_back(entry);
            }
        }
    }
    // Empty evidence is withheld, not an equal context. Require exact
    // expected pairs, retaining ambiguity when the anchor is absent.
    std::set<std::pair<std::uint32_t, std::uint32_t>> observed_pairs;
    for (const auto& [context, members] : partitions)
    {
        (void)context;
        if (members[0].size() == 1u && members[1].size() == 1u)
        {
            observed_pairs.emplace(members[0][0], members[1][0]);
        }
    }
    const std::size_t expected_anchors = mode == e_context_mode::distinct_anchors
        ? 2u : (mode == e_context_mode::partial_anchors ? 1u : 0u);
    std::set<std::pair<std::uint32_t, std::uint32_t>> expected_pairs;
    for (std::size_t index = 0u; index < expected_anchors; ++index)
    {
        expected_pairs.emplace(left->leaves[index], right->leaves[swapped ? 1u - index : index]);
    }
    return anchor_count == expected_anchors && observed_pairs == expected_pairs;
}
bool compare_reconciliation(std::uint32_t base, unsigned mode)
{
    const auto bytes = make_image(base, 40u, 16u);
    const auto file = ee_reference::elf::c_file::open(bytes);
    if (!file)
    {
        return false;
    }
    const auto audit = reference::audit_entry_candidates(*file);
    if (!audit || audit->retained != 3u || audit->withheld != 0u || audit->conflicts != 0u)
    {
        return false;
    }
    const std::set<std::uint32_t> known{base, base + 0x20u, base + 0x40u};
    std::set<std::uint32_t> observed;
    for (const auto& record : audit->records)
    {
        observed.insert(record.address);
    }
    if (observed != known)
    {
        return false;
    }
    // Fixture-declared production inventories; actual private production
    // inventories are accepted only through the separate local CLI mode.
    std::set<std::uint32_t> production;
    if (mode == 0u || mode == 3u)
    {
        production = known;
    }
    else if (mode == 1u)
    {
        production.insert(base);
    }
    if (mode == 3u)
    {
        production.insert(base + 0x30u);
        production.insert(base + 0x1000u);
    }
    const auto summary = reconciliation::compare(*file, *audit, production);
    const std::size_t shared = mode == 0u || mode == 3u ? 3u : mode == 1u ? 1u : 0u;
    if (!summary || summary->shared[0] != shared ||
        summary->reference_only[0] != 3u - shared ||
        summary->production_only_mapped != (mode == 3u ? 1u : 0u) ||
        summary->production_only_unmapped != (mode == 3u ? 1u : 0u))
    {
        return false;
    }
    // Synthetic disposition controls exercise accounting without
    // changing any reference-derived record or production entry.
    reference::s_entry_audit control;
    reference::s_entry_audit_record withheld{};
    withheld.address = base + 0x30u;
    withheld.disposition = reference::e_entry_disposition::withhold_data_hint;
    withheld.pointers = 4u;
    withheld.mixed_pointers = 2u;
    withheld.pointer_only = true;
    withheld.path_bytes = 12u;
    reference::s_entry_audit_record conflict{};
    conflict.address = base + 0x1000u;
    conflict.disposition = reference::e_entry_disposition::conflicting_evidence;
    conflict.calls = 2u;
    conflict.symbols = 3u;
    conflict.section_conflicts = 1u;
    conflict.identifier_bytes = 8u;
    control.records = {withheld, conflict};
    control.withheld = 1u;
    control.conflicts = 1u;
    const auto dispositions = reconciliation::compare(*file, control, production);
    if (!dispositions)
    {
        return false;
    }
    reconciliation::t_inventory inventory;
    for (const auto entry : production)
    {
        reconciliation::t_sources labels{};
        if (entry == base)
        {
            labels[0] = true;
            labels[2] = true;
        }
        else if (entry == base + 0x30u)
        {
            labels[3] = true;
        }
        else if (entry == base + 0x1000u)
        {
            labels[5] = true;
            labels[6] = true;
        }
        else
        {
            labels.back() = true;
        }
        inventory.emplace(entry, labels);
    }
    const auto classified = reconciliation::classify_provenance(*file, *audit, inventory, *summary);
    const auto classified_control = reconciliation::classify_provenance(*file, control, inventory, *dispositions);
    const std::size_t count = mode == 3u ? 1u : 0u;
    const std::size_t has_base = mode == 2u ? 0u : 1u;
    if (!classified || !classified_control ||
        classified->sources[0][0] != has_base ||
        classified->sources[0][2] != has_base ||
        classified->multiple_sources[0] != has_base ||
        classified->sources[0].back() != shared - has_base ||
        classified->sources[3][3] != count ||
        classified->sources[4][5] != count ||
        classified->sources[4][6] != count ||
        classified->multiple_sources[4] != count ||
        classified_control->sources[1][3] != count ||
        classified_control->sources[2][5] != count ||
        classified_control->sources[2][6] != count)
    {
        return false;
    }
    const auto evidence = reconciliation::classify_reference_evidence(*audit, production, *summary);
    const auto control_evidence = reconciliation::classify_reference_evidence(control, production, *dispositions);
    const auto withheld_bucket = mode == 3u ? 1u : 4u;
    const auto conflict_bucket = mode == 3u ? 2u : 5u;
    std::array<std::size_t, reconciliation::reference_evidence_names.size()> expected_withheld{};
    expected_withheld[6] = 1u;
    expected_withheld[9] = 1u;
    expected_withheld[10] = 1u;
    expected_withheld[11] = 1u;
    std::array<std::size_t, reconciliation::reference_evidence_names.size()> expected_conflict{};
    expected_conflict[1] = 1u;
    expected_conflict[2] = 1u;
    expected_conflict[13] = 1u;
    expected_conflict[15] = 1u;
    if (!evidence || !control_evidence ||
        evidence->evidence[0][0] != has_base ||
        evidence->evidence[3][0] != 1u - has_base ||
        control_evidence->evidence[withheld_bucket] != expected_withheld ||
        control_evidence->evidence[conflict_bucket] != expected_conflict)
    {
        return false;
    }
    auto inconsistent = *dispositions;
    ++inconsistent.reference_only[0];
    if (reconciliation::classify_reference_evidence(control, production, inconsistent))
    {
        return false;
    }
    return dispositions->shared[1] == count &&
        dispositions->shared[2] == count &&
        dispositions->reference_only[1] == 1u - count &&
        dispositions->reference_only[2] == 1u - count;
}
}

int main(int argc, char** argv)
{
    if (argc != 1)
    {
        if (argc == 4 && std::string_view(argv[1]) == "--reconcile")
        {
            return reconciliation::run(argv[2], argv[3]);
        }
        if (argc == 4 && std::string_view(argv[1]) == "--reconcile-provenance")
        {
            return reconciliation::run(argv[2], argv[3], true);
        }
        std::cerr << "Usage: ee_reference_discovery_test [--reconcile ELF entries.txt | --reconcile-provenance ELF provenance.tsv]\n";
        return 2;
    }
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
    std::size_t pattern_cases = 0u;
    for (const auto base : {0x00100000u, 0x80100000u})
    {
        for (const auto pattern : {e_pattern::frame, e_pattern::leaf, e_pattern::tail})
        {
            for (const bool alternative : {false, true})
            {
                const bool passed = compare_pattern(base, pattern, alternative);
                ++pattern_cases;
                failures += passed ? 0u : 1u;
                std::cout << "Discovery pattern=" << static_cast<unsigned>(pattern)
                          << " base=" << base << " alternative=" << alternative
                          << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t pointer_cases = 0u;
    for (const auto base : {0x00100000u, 0x80100000u})
    {
        for (const bool writable : {false, true})
        {
            for (const bool extended : {false, true})
            {
                const bool passed = compare_loaded_pointer(base, writable, extended);
                ++pointer_cases;
                failures += passed ? 0u : 1u;
                std::cout << "Discovery loaded pointer base=" << base
                          << " writable=" << writable << " extended=" << extended
                          << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t family_cases = 0u;
    std::size_t table_cases = 0u;
    for (const auto base : {0x00100000u, 0x80100000u})
    {
        for (const bool writable : {false, true})
        {
            for (const auto stride : {8u, 12u, 16u})
            {
                const bool passed = compare_pointer_family(base, stride, writable);
                ++family_cases;
                failures += passed ? 0u : 1u;
                std::cout << "Discovery pointer family base=" << base
                          << " writable=" << writable << " stride=" << stride
                          << " passed=" << passed << '\n';
            }
            for (const bool post_delay : {false, true})
            {
                const bool passed = compare_guarded_table(base, writable, post_delay);
                ++table_cases;
                failures += passed ? 0u : 1u;
                std::cout << "Discovery guarded table base=" << base
                          << " writable=" << writable << " post_delay=" << post_delay
                          << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t object_cases = 0u;
    for (const bool explicit_addend : {false, true})
    {
        for (const auto relation : {e_target_relation::same_name,
            e_target_relation::different_name, e_target_relation::local})
        {
            for (const bool changed_body : {false, true})
            {
                const bool passed = compare_object_pair(explicit_addend, relation, changed_body);
                ++object_cases;
                failures += passed ? 0u : 1u;
                std::cout << "Discovery object pair rela=" << explicit_addend
                          << " target_relation=" << static_cast<unsigned>(relation)
                          << " changed_body=" << changed_body << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t linked_cases = 0u;
    for (const auto base : {0x00100000u, 0x80100000u})
    {
        for (const bool moved_target : {false, true})
        {
            for (const auto variant : {e_linked_variant::relocated,
                e_linked_variant::literal, e_linked_variant::delay})
            {
                const bool passed = compare_linked_pair(base, moved_target, variant);
                ++linked_cases;
                failures += passed ? 0u : 1u;
                std::cout << "Discovery linked pair base=" << base
                          << " moved_target=" << moved_target
                          << " variant=" << static_cast<unsigned>(variant)
                          << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t context_cases = 0u;
    for (const auto base : {0x00100000u, 0x80100000u})
    {
        for (const bool swapped : {false, true})
        {
            for (const auto mode : {e_context_mode::distinct_anchors,
                e_context_mode::duplicate_anchors, e_context_mode::partial_anchors})
            {
                const bool passed = compare_call_context(base, swapped, mode);
                ++context_cases;
                failures += passed ? 0u : 1u;
                std::cout << "Discovery call context base=" << base
                          << " swapped=" << swapped
                          << " mode=" << static_cast<unsigned>(mode)
                          << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t reconciliation_cases = 0u;
    for (const auto base : {0x00100000u, 0x80100000u})
    {
        for (unsigned mode = 0u; mode < 4u; ++mode)
        {
            const bool passed = compare_reconciliation(base, mode);
            ++reconciliation_cases;
            failures += passed ? 0u : 1u;
        }
    }
    const bool parser = reconciliation::check_parser();
    failures += parser ? 0u : 1u;
    const bool provenance_parser = reconciliation::check_provenance_parser();
    failures += provenance_parser ? 0u : 1u;
    std::cout << "Discovery seed/CFG cases=" << cases << " pattern/CFG cases="
              << pattern_cases << " loaded pointer cases=" << pointer_cases
              << " pointer family cases=" << family_cases << " guarded table cases="
              << table_cases << " object matching cases=" << object_cases
              << " linked matching cases=" << linked_cases
              << " call context cases=" << context_cases
              << " reconciliation cases=" << reconciliation_cases
              << " parser passed=" << parser
              << " provenance parser passed=" << provenance_parser << " failures=" << failures << '\n';
    return failures == 0u ? 0 : 1;
}
