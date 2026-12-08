#include <ee_reference/elf.hpp>
#include <ee_reference/mips_field_relocations.hpp>
#include <ee_reference/mips_relocations.hpp>
#include <ee_reference/sony_relocations.hpp>
#include "irx_loader.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>

namespace
{
namespace reference = ee_reference::elf;
using t_image = std::vector<std::uint8_t>;
constexpr std::uint32_t image_offset = 0x100u;
constexpr std::uint32_t module_offset = 0x180u;
constexpr std::uint32_t reloc_offset = 0x1c0u;
constexpr std::uint32_t section_offset = 0x200u;
constexpr std::array<std::uint32_t, 5> types{0u, 2u, 4u, 5u, 6u};

void put16(t_image& bytes, std::size_t offset, std::uint16_t value)
{
    for (unsigned index = 0u; index < 2u; ++index)
    {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (index * 8u));
    }
}

void put32(t_image& bytes, std::size_t offset, std::uint32_t value)
{
    for (unsigned index = 0u; index < 4u; ++index)
    {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (index * 8u));
    }
}

t_image make_module(std::uint16_t type, const std::array<std::uint32_t, 5>& words)
{
    t_image bytes(0x300u, 0u);
    bytes[0] = 0x7fu;
    bytes[1] = 'E';
    bytes[2] = 'L';
    bytes[3] = 'F';
    bytes[4] = 1u;
    bytes[5] = 1u;
    bytes[6] = 1u;
    put16(bytes, 16u, type);
    put16(bytes, 18u, 8u);
    put32(bytes, 20u, 1u);
    put32(bytes, 28u, 52u);
    put32(bytes, 32u, section_offset);
    put16(bytes, 40u, 52u);
    put16(bytes, 42u, 32u);
    put16(bytes, 44u, 2u);
    put16(bytes, 46u, 40u);
    put16(bytes, 48u, 3u);

    const bool ee = type == 0xff90u || type == 0xff91u;
    const std::uint32_t prefix = ee ? 42u : 26u;
    constexpr std::array<std::uint8_t, 5> name{'T', 'E', 'S', 'T', 0u};
    const std::uint32_t metadata_size = prefix + static_cast<std::uint32_t>(name.size());

    put32(bytes, 52u, 1u);
    put32(bytes, 56u, image_offset);
    put32(bytes, 68u, 0x40u);
    put32(bytes, 72u, 0x60u);
    put32(bytes, 76u, 5u);
    put32(bytes, 80u, 4u);
    put32(bytes, 84u, ee ? reference::sony_ee_module : reference::sony_iop_module);
    put32(bytes, 88u, module_offset);
    put32(bytes, 100u, metadata_size);
    put32(bytes, 104u, metadata_size);
    put32(bytes, 112u, 1u);

    put32(bytes, module_offset + 4u, 0u);
    put32(bytes, module_offset + 8u, 0x40u);
    put32(bytes, module_offset + 12u, 0x40u);
    put32(bytes, module_offset + 20u, 0x20u);
    put16(bytes, module_offset + prefix - 2u, 0x0102u);
    for (std::size_t index = 0u; index < name.size(); ++index)
    {
        bytes[module_offset + prefix + index] = name[index];
    }

    // Section zero is NULL. Section one contains the original words.
    put32(bytes, section_offset + 40u + 4u, 1u);
    put32(bytes, section_offset + 40u + 16u, image_offset);
    put32(bytes, section_offset + 40u + 20u, 0x40u);
    put32(bytes, section_offset + 40u + 32u, 4u);
    put32(bytes, section_offset + 80u + 4u, reference::sht_rel);
    put32(bytes, section_offset + 80u + 16u, reloc_offset);
    put32(bytes, section_offset + 80u + 20u, static_cast<std::uint32_t>(types.size() * 8u));
    put32(bytes, section_offset + 80u + 28u, 1u);
    put32(bytes, section_offset + 80u + 32u, 4u);
    put32(bytes, section_offset + 80u + 36u, 8u);
    for (std::size_t index = 0u; index < words.size(); ++index)
    {
        put32(bytes, image_offset + 4u * index, words[index]);
        put32(bytes, reloc_offset + 8u * index, static_cast<std::uint32_t>(4u * index));
        put32(bytes, reloc_offset + 8u * index + 4u, types[index]);
    }
    return bytes;
}

bool check_reference(const reference::c_file& file, bool ee)
{
    const auto metadata = file.program_bytes(1u);
    if (!metadata)
    {
        return false;
    }
    const auto module = reference::parse_module(*metadata, ee);
    const auto count = file.relocation_count(2u);
    bool passed = module.has_value() && module->ee == ee &&
        module->name == "TEST" && module->entry == 0u && module->gp_value == 0x40u &&
        module->text_size == 0x40u && module->data_size == 0u &&
        module->bss_size == 0x20u && module->version == 0x0102u &&
        count.has_value() && *count == types.size();
    for (std::size_t index = 0u; index < types.size(); ++index)
    {
        const auto rel = file.relocation(2u, index);
        passed = passed && rel.has_value() &&
            rel->offset == 4u * index && rel->type == types[index] &&
            rel->symbol_field == 0u && !rel->explicit_addend &&
            rel->domain == reference::e_relocation_domain::sony_module;
    }
    return passed;
}

bool compare_iop(std::uint16_t type, std::uint32_t base, std::uint32_t low)
{
    const std::array<std::uint32_t, 5> raw{
        0x11223344u, 0x24u, 0x08000010u, 0x3c081234u, 0x25080000u | low
    };
    const auto bytes = make_module(type, raw);
    const auto file = reference::c_file::open(bytes);
    if (!file || !check_reference(*file, false))
    {
        return false;
    }

    // In this selected common arithmetic subset, use the load base as
    // the supplied symbol term. This is not ordinary ELF symbol resolution.
    const reference::s_field_terms terms{
        base, base + 8u, 0u, 0u, 0u, reference::e_field_model::local_section
    };
    const auto absolute = reference::project_mips_field(2u, raw[1], terms);
    const auto jump = reference::project_mips_field(4u, raw[2], terms);
    const auto halves = reference::project_mips_halves(raw[3], raw[4], base);
    if (!absolute || !jump || !jump->aligned || jump->jump_region_matches != true)
    {
        return false;
    }
    const std::array<std::uint32_t, 5> expected{
        raw[0], absolute->projected, jump->projected, halves.hi_word, halves.lo_word
    };
    iop::c_cpu cpu;
    iop::s_irx_module module{};
    bool passed = iop::load_irx(cpu, bytes, base, &module) == iop::e_irx_load_result::success &&
        module.m_name == "TEST" && module.m_base == base && module.m_entry == base &&
        module.m_gp == base + 0x40u && module.m_text_size == 0x40u &&
        module.m_size == 0x60u && module.m_exports.empty();
    for (std::size_t index = 0u; index < expected.size(); ++index)
    {
        std::uint32_t word = 0u;
        passed = passed && cpu.read32(base + static_cast<std::uint32_t>(4u * index), &word) &&
            word == expected[index];
    }
    std::uint32_t bss = 1u;
    return passed && cpu.read32(base + 0x5cu, &bss) && bss == 0u;
}
bool compare_high_group(std::uint16_t type, std::uint32_t base, std::uint32_t low)
{
    // V1 groups consecutive highs with a shared low; V2 uses adjacent pairs.
    const bool v2 = type == 0xff81u;
    const std::uint32_t lo = 0x25080000u | low;
    const std::uint32_t hi_a = 0x3c081234u;
    const std::uint32_t hi_b = 0x3c09fedcu;
    const std::array<std::uint32_t, 5> raw = v2
        ? std::array<std::uint32_t, 5>{hi_a, lo, hi_b, lo, 0x11223344u}
        : std::array<std::uint32_t, 5>{hi_a, hi_b, lo, 0x11223344u, 0x55667788u};
    const std::array<std::uint32_t, 5> kinds = v2
        ? std::array<std::uint32_t, 5>{5u, 6u, 5u, 6u, 0u}
        : std::array<std::uint32_t, 5>{5u, 5u, 6u, 0u, 0u};
    auto bytes = make_module(type, raw);
    for (std::size_t index = 0u; index < kinds.size(); ++index)
    {
        put32(bytes, reloc_offset + index * 8u + 4u, kinds[index]);
    }
    const auto file = reference::c_file::open(bytes);
    if (!file)
    {
        return false;
    }
    const auto count = file->relocation_count(2u);
    bool passed = count.has_value() && *count == kinds.size();
    for (std::size_t index = 0u; index < kinds.size(); ++index)
    {
        const auto rel = file->relocation(2u, index);
        passed = passed && rel.has_value() && rel->type == kinds[index] &&
            rel->offset == index * 4u && rel->domain == reference::e_relocation_domain::sony_module;
    }
    const auto a = reference::project_mips_halves(hi_a, lo, base);
    const auto b = reference::project_mips_halves(hi_b, lo, base);
    const std::array<std::uint32_t, 5> expected = v2
        ? std::array<std::uint32_t, 5>{a.hi_word, a.lo_word, b.hi_word, b.lo_word, raw[4]}
        : std::array<std::uint32_t, 5>{a.hi_word, b.hi_word, b.lo_word, raw[3], raw[4]};
    iop::c_cpu cpu;
    iop::s_irx_module module{};
    passed = passed && iop::load_irx(cpu, bytes, base, &module) == iop::e_irx_load_result::success;
    for (std::size_t index = 0u; index < expected.size(); ++index)
    {
        std::uint32_t word = 0u;
        passed = passed && cpu.read32(base + static_cast<std::uint32_t>(index * 4u), &word) &&
            word == expected[index];
    }
    return passed;
}

bool compare_erx_chain(std::uint16_t type, bool reverse, std::uint32_t addend)
{
    constexpr std::uint32_t base = 0x20000u;
    const std::uint32_t first = reverse ? 8u : 0u;
    const std::uint32_t second = reverse ? 0u : 8u;
    const std::array<std::uint32_t, 5> raw = reverse
        ? std::array<std::uint32_t, 5>{0x3c080000u, 0u, 0x3c09fffeu, 0u, 0u}
        : std::array<std::uint32_t, 5>{0x3c080002u, 0u, 0x3c090000u, 0u, 0u};
    auto bytes = make_module(type, raw);
    // Sony ADDEND stores the addend in the offset field, not a site.
    const std::array<std::uint32_t, 5> offsets{first, addend, 12u, 16u, 4u};
    const std::array<std::uint32_t, 5> kinds{reference::sony_mhi16, reference::sony_addend, 6u, 6u, 0u};
    for (std::size_t index = 0u; index < offsets.size(); ++index)
    {
        put32(bytes, reloc_offset + index * 8u, offsets[index]);
        put32(bytes, reloc_offset + index * 8u + 4u, kinds[index]);
    }
    const auto file = reference::c_file::open(bytes);
    if (!file)
    {
        return false;
    }
    const auto count = file->relocation_count(2u);
    if (!count || *count != kinds.size())
    {
        return false;
    }
    std::array<reference::s_relocation, 5> records{};
    for (std::size_t index = 0u; index < records.size(); ++index)
    {
        const auto rel = file->relocation(2u, index);
        if (!rel || rel->offset != offsets[index] || rel->type != kinds[index])
        {
            return false;
        }
        records[index] = *rel;
    }
    const auto group = reference::observe_erx_mhi16_group(records, 0u);
    const auto words = file->section_bytes(1u);
    if (!group || !words || group->following_lo16_count != 2u ||
        group->pair.first_address != first || group->pair.addend_raw != addend)
    {
        return false;
    }
    const auto before = bytes;
    const auto projection = reference::project_mhi16_chain(group->pair, 0u, *words, base);
    const auto high = static_cast<std::uint32_t>(
        ((static_cast<std::uint64_t>(base) + addend + 0x8000u) >> 16u) & 0xffffu);
    return projection.has_value() && projection->words.size() == 2u &&
        projection->relocated_addend == base + addend &&
        projection->words[0].address == first && projection->words[1].address == second &&
        projection->words[0].before == raw[first / 4u] &&
        projection->words[1].before == raw[second / 4u] &&
        projection->words[0].after == ((raw[first / 4u] & 0xffff0000u) | high) &&
        projection->words[1].after == ((raw[second / 4u] & 0xffff0000u) | high) &&
        bytes == before;
}
bool compare_standalone_fields(std::uint16_t type, std::uint32_t base, std::uint32_t value)
{
    // Independent low-half relocation without a pending high, plus
    // modulo-32-bit absolute arithmetic and untouched NONE records.
    const std::array<std::uint32_t, 5> raw{
        value, 0x25080000u | (value & 0xffffu), 0x11223344u,
        0x3c090000u, 0x55667788u
    };
    constexpr std::array<std::uint32_t, 5> kinds{2u, 6u, 0u, 0u, 0u};
    auto bytes = make_module(type, raw);
    for (std::size_t index = 0u; index < kinds.size(); ++index)
    {
        put32(bytes, reloc_offset + 8u * index + 4u, kinds[index]);
    }
    const auto file = reference::c_file::open(bytes);
    if (!file)
    {
        return false;
    }
    const auto count = file->relocation_count(2u);
    bool passed = count.has_value() && *count == kinds.size();
    for (std::size_t index = 0u; index < kinds.size(); ++index)
    {
        const auto rel = file->relocation(2u, index);
        passed = passed && rel.has_value() && rel->type == kinds[index] &&
            rel->offset == index * 4u &&
            rel->domain == reference::e_relocation_domain::sony_module;
    }
    const reference::s_field_terms terms{
        base, base, 0u, 0u, 0u, reference::e_field_model::local_section
    };
    const auto absolute = reference::project_mips_field(2u, raw[0], terms);
    if (!absolute)
    {
        return false;
    }
    const std::array<std::uint32_t, 5> expected{
        absolute->projected, reference::project_mips_low(raw[1], base),
        raw[2], raw[3], raw[4]
    };
    iop::c_cpu cpu;
    iop::s_irx_module module{};
    passed = passed && iop::load_irx(cpu, bytes, base, &module) ==
        iop::e_irx_load_result::success;
    for (std::size_t index = 0u; index < expected.size(); ++index)
    {
        std::uint32_t word = 0u;
        passed = passed && cpu.read32(base + static_cast<std::uint32_t>(4u * index), &word) &&
            word == expected[index];
    }
    return passed;
}

bool compare_no_relocations(std::uint16_t type, std::uint32_t base, bool stripped)
{
    constexpr std::array<std::uint32_t, 5> raw{
        0x11223344u, 0x55667788u, 0x3c081234u, 0x25088000u, 0x08000010u
    };
    auto bytes = make_module(type, raw);
    if (stripped)
    {
        put32(bytes, 32u, 0u);
        put16(bytes, 46u, 0u);
        put16(bytes, 48u, 0u);
    }
    else
    {
        put32(bytes, section_offset + 80u + 20u, 0u);
    }
    const auto file = reference::c_file::open(bytes);
    if (!file)
    {
        return false;
    }
    const auto metadata = file->program_bytes(1u);
    if (!metadata)
    {
        return false;
    }
    const auto expected = reference::parse_module(*metadata, false);
    bool passed = expected.has_value();
    if (stripped)
    {
        passed = passed && file->header().shnum == 0u;
    }
    else
    {
        const auto count = file->relocation_count(2u);
        passed = passed && count.has_value() && *count == 0u;
    }
    iop::c_cpu cpu;
    iop::s_irx_module module{};
    passed = passed && iop::load_irx(cpu, bytes, base, &module) ==
        iop::e_irx_load_result::success &&
        module.m_name == expected->name &&
        module.m_entry == base + expected->entry &&
        module.m_gp == base + expected->gp_value &&
        module.m_text_size == expected->text_size &&
        module.m_size == 0x60u;
    for (std::size_t index = 0u; index < raw.size(); ++index)
    {
        std::uint32_t word = 0u;
        passed = passed && cpu.read32(base + static_cast<std::uint32_t>(4u * index), &word) &&
            word == raw[index];
    }
    return passed;
}
}

int main()
{
    std::size_t cases = 0u;
    std::size_t failures = 0u;
    for (const auto type : {std::uint16_t{0xff80u}, std::uint16_t{0xff81u}})
    {
        for (const auto base : {0x20000u, 0x28000u, 0x2fff0u})
        {
            for (const auto low : {0u, 1u, 0x7fffu, 0x8000u, 0xffffu})
            {
                const bool passed = compare_iop(type, base, low);
                ++cases;
                failures += passed ? 0u : 1u;
                std::cout << "IRX type=" << type << " base=" << base
                          << " low=" << low << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t erx_cases = 0u;
    for (const auto type : {std::uint16_t{0xff90u}, std::uint16_t{0xff91u}})
    {
        const auto bytes = make_module(type, {});
        const auto file = reference::c_file::open(bytes);
        const bool passed = file.has_value() && check_reference(*file, true);
        ++erx_cases;
        failures += passed ? 0u : 1u;
    }
    std::size_t high_cases = 0u;
    for (const auto type : {std::uint16_t{0xff80u}, std::uint16_t{0xff81u}})
    {
        for (const auto base : {0x20000u, 0x28000u, 0x2fff0u})
        {
            for (const auto low : {0u, 1u, 0x7fffu, 0x8000u, 0xffffu})
            {
                const bool passed = compare_high_group(type, base, low);
                ++high_cases;
                failures += passed ? 0u : 1u;
                std::cout << "IRX high group type=" << type << " base=" << base
                          << " low=" << low << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t chain_cases = 0u;
    for (const auto type : {std::uint16_t{0xff90u}, std::uint16_t{0xff91u}})
    {
        for (const bool reverse : {false, true})
        {
            for (const auto addend : {0u, 0x7fffu, 0x8000u})
            {
                const bool passed = compare_erx_chain(type, reverse, addend);
                ++chain_cases;
                failures += passed ? 0u : 1u;
                std::cout << "ERX chain type=" << type << " reverse=" << reverse
                          << " addend=" << addend << " passed=" << passed << '\n';
            }
        }
    }
    std::size_t field_cases = 0u;
    std::size_t empty_cases = 0u;
    for (const auto type : {std::uint16_t{0xff80u}, std::uint16_t{0xff81u}})
    {
        for (const auto base : {0x20000u, 0x28000u, 0x2fff0u})
        {
            for (const auto value : {0u, 0x7fffu, 0x8000u, 0xffffffffu})
            {
                const bool passed = compare_standalone_fields(type, base, value);
                ++field_cases;
                failures += passed ? 0u : 1u;
                std::cout << "IRX standalone fields type=" << type << " base=" << base
                          << " value=" << value << " passed=" << passed << '\n';
            }
            for (const bool stripped : {false, true})
            {
                const bool passed = compare_no_relocations(type, base, stripped);
                ++empty_cases;
                failures += passed ? 0u : 1u;
                std::cout << "IRX no relocations type=" << type << " base=" << base
                          << " stripped=" << stripped << " passed=" << passed << '\n';
            }
        }
    }
    std::cout << "IRX actual loader cases=" << cases << " IRX high group cases=" << high_cases
              << " ERX metadata-only cases=" << erx_cases << " ERX reference chain cases="
              << chain_cases << " IRX standalone field cases=" << field_cases
              << " IRX empty relocation cases=" << empty_cases
              << " failures=" << failures << '\n';
    return failures == 0u ? 0 : 1;
}
