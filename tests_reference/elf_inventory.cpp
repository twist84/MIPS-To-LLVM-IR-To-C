#include <ee_reference/elf.hpp>
#include "elf_loader.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>

namespace
{
namespace reference = ee_reference::elf;
using t_image = std::array<std::uint8_t, 1024>;
constexpr std::uint32_t text_address = 0x00100000u;
constexpr std::uint32_t data_address = 0x00101000u;
constexpr std::uint32_t section_offset = 0x200u;
constexpr std::uint32_t string_offset = 0x160u;
constexpr std::uint32_t symbol_offset = 0x180u;

void put16(t_image& bytes, std::size_t offset, std::uint16_t value)
{
    for (unsigned index = 0; index < 2u; ++index)
    {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (8u * index));
    }
}

void put32(t_image& bytes, std::size_t offset, std::uint32_t value)
{
    for (unsigned index = 0; index < 4u; ++index)
    {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (8u * index));
    }
}

void program(t_image& bytes, std::size_t offset, std::uint32_t file_offset,
             std::uint32_t address, std::uint32_t flags)
{
    put32(bytes, offset, 1u);
    put32(bytes, offset + 4u, file_offset);
    put32(bytes, offset + 8u, address);
    put32(bytes, offset + 12u, address);
    put32(bytes, offset + 16u, 16u);
    put32(bytes, offset + 20u, 32u);
    put32(bytes, offset + 24u, flags);
    put32(bytes, offset + 28u, 4u);
}

void section(t_image& bytes, unsigned index, std::uint32_t type,
             std::uint32_t address, std::uint32_t offset, std::uint32_t size,
             std::uint32_t link, std::uint32_t stride,
             std::uint16_t section_stride = 40u)
{
    const auto at = section_offset + static_cast<std::size_t>(section_stride) * index;
    put32(bytes, at + 4u, type);
    put32(bytes, at + 12u, address);
    put32(bytes, at + 16u, offset);
    put32(bytes, at + 20u, size);
    put32(bytes, at + 24u, link);
    put32(bytes, at + 32u, 4u);
    put32(bytes, at + 36u, stride);
}

void symbol(t_image& bytes, unsigned index, unsigned stride,
            std::uint32_t name, std::uint32_t value, std::uint8_t info)
{
    const auto at = symbol_offset + index * stride;
    put32(bytes, at, name);
    put32(bytes, at + 4u, value);
    put32(bytes, at + 8u, 4u);
    bytes[at + 12u] = info;
    put16(bytes, at + 14u, 1u);
}

t_image make_image(std::uint16_t type, std::uint16_t program_stride,
                   std::uint32_t symbol_stride,
                   std::uint16_t section_stride = 40u,
                   std::uint32_t symbol_type = 2u)
{
    t_image bytes{};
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
    put32(bytes, 24u, text_address);
    put32(bytes, 28u, 52u);
    put32(bytes, 32u, section_offset);
    put32(bytes, 36u, 0x00920000u);
    put16(bytes, 40u, 52u);
    put16(bytes, 42u, program_stride);
    put16(bytes, 44u, 2u);
    put16(bytes, 46u, section_stride);
    put16(bytes, 48u, 4u);
    program(bytes, 52u, 0x100u, text_address, 5u);
    program(bytes, 52u + program_stride, 0x140u, data_address, 6u);
    for (unsigned index = 0; index < 16u; ++index)
    {
        bytes[0x100u + index] = static_cast<std::uint8_t>(index + 1u);
        bytes[0x140u + index] = static_cast<std::uint8_t>(index + 33u);
    }
    constexpr std::array<std::uint8_t, 11> names{0, 's', 't', 'a', 'r', 't', 0, 'o', 'b', 'j', 0};
    std::copy(names.begin(), names.end(), bytes.begin() + string_offset);
    section(bytes, 1u, 1u, text_address, 0x100u, 16u, 0u, 0u, section_stride);
    section(bytes, 2u, 3u, 0u, string_offset, static_cast<std::uint32_t>(names.size()),
        0u, 0u, section_stride);
    section(bytes, 3u, symbol_type, 0u, symbol_offset, 3u * symbol_stride,
        2u, symbol_stride, section_stride);
    put32(bytes, section_offset + 3u * section_stride + 28u, 1u);
    symbol(bytes, 1u, symbol_stride, 1u, text_address, 0x12u);
    symbol(bytes, 2u, symbol_stride, 7u, text_address + 4u, 0x11u);
    return bytes;
}

bool check_segments(const reference::c_file& expected, const ee::elf_loader& actual)
{
    if (actual.entry_point() != expected.header().entry ||
        actual.machine() != expected.header().machine || actual.segments().size() != 2u)
    {
        return false;
    }
    bool passed = true;
    for (std::size_t index = 0; index < actual.segments().size(); ++index)
    {
        const auto p = expected.program(index);
        const auto bytes = expected.program_bytes(index);
        const auto& seg = actual.segments()[index];
        passed = passed && p.has_value() && bytes.has_value() &&
            seg.vaddr == p->vaddr && seg.paddr == p->paddr &&
            seg.filesz == p->filesz && seg.memsz == p->memsz &&
            seg.offset == p->offset && seg.align == p->align &&
            seg.executable == ((p->flags & 1u) != 0u) &&
            seg.writable == ((p->flags & 2u) != 0u) &&
            seg.readable == ((p->flags & 4u) != 0u) &&
            std::equal(seg.data.begin(), seg.data.end(), bytes->begin(), bytes->end());
    }
    std::uint32_t word = 0;
    passed = passed && actual.read32_at(text_address, &word) && word == 0x04030201u &&
        actual.is_executable_address(text_address + 20u) &&
        !actual.is_executable_address(data_address) &&
        !actual.read32_at(text_address + 16u, &word);
    return passed;
}

bool check_symbols(const reference::c_file& expected, const ee::elf_loader& actual)
{
    const auto count = expected.symbol_count(3u);
    bool passed = count.has_value() && *count == actual.symbols().size();
    if (passed)
    {
        for (std::size_t index = 0; index < *count; ++index)
        {
            const auto sym = expected.symbol(3u, index);
            const auto& observed = actual.symbols()[index];
            passed = passed && sym.has_value() && observed.name == sym->name &&
                observed.value == sym->value && observed.size == sym->size &&
                observed.is_function == ((sym->info & 15u) == 2u) &&
                observed.is_undefined == (sym->shndx == 0u);
        }
    }
    return passed;
}
bool check_optional_symbols()
{
    std::size_t cases = 0;
    std::size_t failures = 0;
    for (const auto type : {std::uint16_t{1}, std::uint16_t{2}})
    {
        for (const bool stripped : {false, true})
        {
            for (const auto section_stride : {std::uint16_t{40}, std::uint16_t{48}})
            {
                auto bytes = make_image(type, 32u, 16u, section_stride);
                if (stripped)
                {
                    put32(bytes, 32u, 0u);
                    put16(bytes, 46u, 0u);
                    put16(bytes, 48u, 0u);
                }
                else
                {
                    // Linked empty symbol and string tables occur in EE images.
                    put32(bytes, section_offset + 2u * section_stride + 20u, 0u);
                    put32(bytes, section_offset + 3u * section_stride + 20u, 0u);
                }
                const auto expected = reference::c_file::open(bytes);
                ee::elf_loader actual;
                bool passed = expected.has_value() &&
                    actual.load_buffer(bytes.data(), bytes.size()) &&
                    check_segments(*expected, actual) && actual.symbols().empty();
                if (passed && !stripped)
                {
                    const auto count = expected->symbol_count(3u);
                    passed = count.has_value() && *count == 0u;
                }
                if (passed)
                {
                    passed = actual.find_symbol(text_address) == nullptr &&
                        actual.find_function_at(text_address) == nullptr;
                }
                ++cases;
                failures += passed ? 0u : 1u;
                std::cout << "ELF optional symbols type=" << type << " stripped=" << stripped
                          << " shstride=" << section_stride << " passed=" << passed << '\n';
            }
        }
    }
    std::cout << "ELF optional symbol cases=" << cases << " failures=" << failures << '\n';
    return failures == 0;
}

bool check_constant_word(const ee::elf_loader& actual, std::uint32_t address,
                         bool expected_readable, std::uint32_t expected_word = 0u)
{
    std::uint32_t word = 0u;
    const bool readable = actual.read32_const_at(address, &word);
    return readable == expected_readable && (!readable || word == expected_word);
}

bool check_relocation_inventory()
{
    constexpr std::uint32_t relocation_offset = 0x1d0u;
    constexpr std::uint32_t rel_type = 9u;
    constexpr std::uint32_t rela_type = 4u;
    std::size_t cases = 0;
    std::size_t failures = 0;
    for (const auto type : {rel_type, rela_type})
    {
        const auto minimum = type == rel_type ? 8u : 12u;
        for (const auto stride : {minimum, minimum + 4u})
        {
            for (const bool reverse : {false, true})
            {
                auto bytes = make_image(2u, 32u, 16u);
                put16(bytes, 48u, 5u);
                section(bytes, 4u, type, 0u, relocation_offset, 2u * stride, 3u, stride);
                put32(bytes, section_offset + 4u * 40u + 28u, 1u);
                const std::array<std::uint32_t, 2> targets{
                    text_address + (reverse ? 4u : 12u),
                    text_address + (reverse ? 12u : 4u)
                };
                for (std::size_t index = 0; index < targets.size(); ++index)
                {
                    const auto at = relocation_offset + index * stride;
                    put32(bytes, at, targets[index]);
                    put32(bytes, at + 4u, ((static_cast<std::uint32_t>(index) + 1u) << 8u) | 2u);
                    if (type == rela_type)
                    {
                        put32(bytes, at + 8u, index == 0u ? 0xfffffffcu : 4u);
                    }
                }
                const auto expected = reference::c_file::open(bytes);
                ee::elf_loader actual;
                bool passed = expected.has_value() && actual.load_buffer(bytes.data(), bytes.size());
                if (passed)
                {
                    const auto count = expected->relocation_count(4u);
                    passed = count.has_value() && *count == targets.size();
                    for (std::size_t index = 0; index < targets.size(); ++index)
                    {
                        const auto relocation = expected->relocation(4u, index);
                        passed = passed && relocation.has_value() &&
                            relocation->offset == targets[index] &&
                            relocation->symbol_field == index + 1u && relocation->type == 2u &&
                            relocation->domain == reference::e_relocation_domain::ordinary_elf &&
                            relocation->explicit_addend.has_value() == (type == rela_type);
                        if (passed && type == rela_type)
                        {
                            passed = *relocation->explicit_addend == (index == 0u ? -4 : 4);
                        }
                    }
                    // The reference inspects records; the production loader
                    // uses offsets to refuse static constant-pointer evidence.
                    // A conservative rejection is not relocation application.
                    passed = passed && check_constant_word(actual, text_address, true, 0x04030201u) &&
                        check_constant_word(actual, text_address + 4u, false) &&
                        check_constant_word(actual, text_address + 8u, false) &&
                        check_constant_word(actual, text_address + 12u, false) &&
                        check_constant_word(actual, data_address, false) &&
                        check_constant_word(actual, text_address + 16u, false);
                    std::uint32_t original = 0u;
                    passed = passed && actual.read32_at(text_address + 4u, &original) &&
                        original == 0x08070605u;
                }
                ++cases;
                failures += passed ? 0u : 1u;
                std::cout << "ELF relocation type=" << type << " stride=" << stride
                          << " reverse=" << reverse << " passed=" << passed << '\n';
            }
        }
    }
    std::cout << "ELF relocation guard cases=" << cases << " failures=" << failures << '\n';
    return failures == 0;
}
}

int main()
{
    std::size_t cases = 0;
    std::size_t failures = 0;
    std::size_t extended_symbol_observations = 0;
    for (const auto type : {std::uint16_t{1}, std::uint16_t{2}})
    {
        for (const auto program_stride : {std::uint16_t{32}, std::uint16_t{40}})
        {
            for (const auto section_stride : {std::uint16_t{40}, std::uint16_t{48}})
            {
                for (const auto symbol_stride : {16u, 20u})
                {
                    for (const auto symbol_type : {2u, 11u})
                    {
                        const auto bytes = make_image(type, program_stride, symbol_stride,
                            section_stride, symbol_type);
                        const auto expected = reference::c_file::open(bytes);
                        ee::elf_loader actual;
                        const bool loaded = actual.load_buffer(bytes.data(), bytes.size());
                        const bool mapped = expected.has_value() && loaded && check_segments(*expected, actual);
                        const bool symbols = mapped && check_symbols(*expected, actual);
                        const bool passed = mapped && symbols;
                        ++cases;
                        failures += passed ? 0u : 1u;
                        extended_symbol_observations += mapped && symbol_stride == 20u && !symbols ? 1u : 0u;
                        std::cout << "ELF type=" << type << " phstride=" << program_stride
                                  << " shstride=" << section_stride << " symstride=" << symbol_stride
                                  << " symtype=" << symbol_type << " mapped=" << mapped
                                  << " symbols_equal=" << symbols << '\n';
                    }
                }
            }
        }
    }
    std::cout << "ELF valid fixture cases=" << cases << " failures=" << failures
              << " extended_symbol_observations=" << extended_symbol_observations << '\n';
    const bool optional_symbols = check_optional_symbols();
    const bool relocations = check_relocation_inventory();
    return failures == 0 && optional_symbols && relocations ? 0 : 1;
}
