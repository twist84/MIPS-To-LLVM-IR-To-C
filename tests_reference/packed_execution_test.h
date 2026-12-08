#pragma once

#include "packed_corpus.h"
#include <ee_reference/primary_constraints.hpp>
#include "ee_decoder.h"

namespace
{
using t_packed_value = ee_reference::s_integer_gpr;

// Construct mixed lanes from a rotating edge inventory, covering all edge pairs
// at each lane position without relying on host byte order.
t_packed_value packed_edges(unsigned width, unsigned index, unsigned stride)
{
    const std::uint64_t mask = ~std::uint64_t{0} >> (64u - width);
    const std::uint64_t sign = std::uint64_t{1} << (width - 1u);
    const std::array<std::uint64_t, 16> values{0u, 1u, 2u, sign - 2u, sign - 1u,
        sign, sign + 1u, mask - 2u, mask - 1u, mask, mask / 3u, (mask / 3u) * 2u,
        0x0123456789abcdefULL & mask, 0xfedcba9876543210ULL & mask, sign / 2u, sign / 2u + 1u};
    t_packed_value result{};
    for (unsigned lane = 0u; lane < 128u / width; ++lane)
    {
        const auto bit = lane * width;
        result[bit / 64u] |= values[(index + lane * stride) % values.size()] << (bit % 64u);
    }
    return result;
}

t_packed_value packed_bytes(unsigned value, unsigned stride)
{
    t_packed_value result{};
    for (unsigned lane = 0u; lane < 16u; ++lane)
    {
        result[lane / 8u] |= std::uint64_t{(value + lane * stride) & 255u} << ((lane % 8u) * 8u);
    }
    return result;
}

bool compare_packed(ee::ee_memory& memory)
{
    std::uint64_t seed = 0x3dbf89142218c065ULL;
    std::size_t words = 0u, directed = 0u, randomized = 0u, zero_controls = 0u, exhaustive = 0u;
    const auto ok = packed_corpus::visit([&](const auto& op, const auto& regs, std::uint32_t word)
    {
        const auto decoded = ee_reference::decode_ee(word);
        if (!decoded.instruction || decoded.status != ee_reference::e_selector_status::recognized ||
            decoded.instruction->name != op.name || ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID ||
            ee_reference::specified_encoding_fields(*decoded.instruction, word) != ee_reference::e_spec_constraint::matches)
        {
            std::fprintf(stderr, "Packed decode mismatch %08x\n", static_cast<unsigned>(word));
            return false;
        }
        ++words;
        const auto compare = [&](const t_packed_value& a, const t_packed_value& b, bool dirty_zero)
        {
            ee::s_ee_cpu_state initial{};
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
            }
            if (!dirty_zero)
            {
                initial.m_gpr[0] = {};
            }
            if (regs.rs != 0u)
            {
                initial.m_gpr[regs.rs] = {a[0], a[1]};
            }
            if (regs.rt != 0u && regs.rt != regs.rs)
            {
                initial.m_gpr[regs.rt] = {b[0], b[1]};
            }
            initial.m_hi = next_value(seed);
            initial.m_lo = next_value(seed);
            initial.m_hi1 = next_value(seed);
            initial.m_lo1 = next_value(seed);
            initial.m_sa = static_cast<std::uint32_t>(next_value(seed)) & 127u;
            initial.m_pc = entry_pc;
            ee_reference::s_integer_local_state reference{};
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                reference.gpr[reg] = {initial.m_gpr[reg].m_lo, initial.m_gpr[reg].m_hi};
            }
            const auto before = reference.gpr;
            if (ee_reference::retire_integer_candidate(reference, word) != ee_reference::e_integer_local_status::completed)
            {
                return false;
            }
            const auto matches = [&](const ee::s_ee_cpu_state& cpu, const auto& expected)
            {
                if (cpu.m_hi != initial.m_hi || cpu.m_lo != initial.m_lo || cpu.m_hi1 != initial.m_hi1 ||
                    cpu.m_lo1 != initial.m_lo1 || cpu.m_sa != initial.m_sa)
                {
                    return false;
                }
                for (unsigned reg = 0u; reg < 32u; ++reg)
                {
                    if (cpu.m_gpr[reg].m_lo != expected[reg][0] || cpu.m_gpr[reg].m_hi != expected[reg][1])
                    {
                        std::fprintf(stderr, "Packed GPR mismatch %08x reg %u\n", static_cast<unsigned>(word), reg);
                        return false;
                    }
                }
                return true;
            };
            auto cpu = initial;
            memory.write32(entry_pc, word);
            const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 1u);
            if (result.m_result != ee::e_ee_ram_result::UNSUPPORTED || result.m_instructions != 0u ||
                result.m_pc != entry_pc || cpu.m_pc != entry_pc || result.m_opcode != word ||
                result.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                cpu.m_exit_reason != initial.m_exit_reason || !matches(cpu, before))
            {
                std::fprintf(stderr, "Packed callback boundary mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            cpu = initial;
            const auto function = scalar_native::find(word);
            constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
            if (function == nullptr || function(&cpu, nullptr) != dispatch || cpu.m_pc != entry_pc + 4u ||
                cpu.m_exit_reason != dispatch || !matches(cpu, reference.gpr))
            {
                std::fprintf(stderr, "Packed native mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#endif
            return true;
        };
        for (unsigned a = 0u; a < 16u; ++a)
        {
            for (unsigned b = 0u; b < 16u; ++b)
            {
                if (!compare(packed_edges(op.width, a, 3u), packed_edges(op.width, b, 5u), false))
                {
                    return false;
                }
                ++directed;
            }
        }
        for (unsigned index = 0u; index < 256u; ++index)
        {
            const t_packed_value a{next_value(seed), next_value(seed)}, b{next_value(seed), next_value(seed)};
            if (!compare(a, b, false))
            {
                return false;
            }
            ++randomized;
        }
        if (!compare(packed_edges(op.width, 5u, 3u), packed_edges(op.width, 9u, 5u), true))
        {
            return false;
        }
        ++zero_controls;
        // For distinct sources/destination, every byte lane receives all 65536
        // pairs. Different offsets make adjacent lanes independently exercise carries.
        if (op.width == 8u && regs.rs == 1u && regs.rt == 2u && regs.rd == 3u)
        {
            for (unsigned a = 0u; a < 256u; ++a)
            {
                for (unsigned b = 0u; b < 256u; ++b)
                {
                    if (!compare(packed_bytes(a, 17u), packed_bytes(b, 29u), false))
                    {
                        return false;
                    }
                    ++exhaustive;
                }
            }
        }
        return true;
    });
    std::printf("packed words=%zu directed=%zu random=%zu zero_controls=%zu exhaustive=%zu\n",
        words, directed, randomized, zero_controls, exhaustive);
    return ok && words == 264u && directed == 67584u && randomized == 67584u &&
        zero_controls == 264u && exhaustive == 393216u;
}
}
