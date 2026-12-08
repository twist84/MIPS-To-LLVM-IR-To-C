#pragma once

#include "packed_bank_corpus.h"
#include <ee_reference/primary_constraints.hpp>
#include "ee_decoder.h"
#include <algorithm>
#include <bit>

namespace
{
bool compare_packed_bank(ee::ee_memory& memory)
{
#ifdef EE_REFERENCE_NATIVE_SCALAR
    using kind = packed_bank_corpus::e_kind;
#endif
    // Signed halfword and word saturation boundaries, with unrelated upper words.
    constexpr std::array<std::uint32_t, 16> bank_edges{0u, 1u, 0x7ffeu, 0x7fffu, 0x8000u,
        0x8001u, 0xffff7fffu, 0xffff8000u, 0xffff8001u, 0xfffffffeu, 0xffffffffu,
        0x7ffffffeu, 0x7fffffffu, 0x80000000u, 0x80000001u, 0x12345678u};
    std::uint64_t seed = 0x8fb7d42a3c6e5091ULL;
    std::size_t words = 0u, directed = 0u, randomized = 0u, zero_controls = 0u;
    const bool ok = packed_bank_corpus::visit([&](const auto& op, const auto& regs, std::uint32_t word)
    {
        const auto decoded = ee_reference::decode_ee(word);
        if (!decoded.instruction || decoded.status != ee_reference::e_selector_status::recognized ||
            decoded.instruction->name != op.name || ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID ||
            ee_reference::specified_encoding_fields(*decoded.instruction, word) != ee_reference::e_spec_constraint::matches)
        {
            std::fprintf(stderr, "Packed bank decode mismatch %08x\n", static_cast<unsigned>(word));
            return false;
        }
        ++words;
        const auto compare = [&](const std::array<std::uint64_t, 4>& banks,
            const ee_reference::s_integer_gpr& operand, bool dirty_zero)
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
                initial.m_gpr[regs.rs] = {operand[0], operand[1]};
            }
            initial.m_lo = banks[0];
            initial.m_hi = banks[1];
            initial.m_lo1 = banks[2];
            initial.m_hi1 = banks[3];
            initial.m_sa = static_cast<std::uint32_t>(next_value(seed)) & 127u;
            initial.m_pc = entry_pc;
            ee_reference::s_integer_local_state reference{};
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                reference.gpr[reg] = {initial.m_gpr[reg].m_lo, initial.m_gpr[reg].m_hi};
            }
            const auto before = reference.gpr;
            if (ee_reference::retire_integer_candidate(reference, word) != ee_reference::e_integer_local_status::unsupported ||
                reference.gpr != before)
            {
                return false;
            }
            auto cpu = initial;
            memory.write32(entry_pc, word);
            const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 1u);
            if (result.m_result != ee::e_ee_ram_result::UNSUPPORTED || result.m_instructions != 0u ||
                result.m_pc != entry_pc || cpu.m_pc != entry_pc || result.m_opcode != word ||
                result.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                cpu.m_exit_reason != initial.m_exit_reason || !same_hilo_state(cpu, initial))
            {
                std::fprintf(stderr, "Packed bank callback mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            auto expected = initial;
            const auto source = reference.read(regs.rs);
            ee_reference::s_integer_gpr destination{};
            switch (op.kind)
            {
            case kind::read_hi:
                destination = {banks[1], banks[3]};
                break;
            case kind::read_lo:
                destination = {banks[0], banks[2]};
                break;
            case kind::write_hi:
                expected.m_hi = source[0];
                expected.m_hi1 = source[1];
                break;
            case kind::write_lo:
                expected.m_lo = source[0];
                expected.m_lo1 = source[1];
                break;
            case kind::lw:
            case kind::uw:
                for (unsigned index = 0u; index < 4u; ++index)
                {
                    const auto value = static_cast<std::uint32_t>(banks[index] >> (op.kind == kind::uw ? 32u : 0u));
                    destination[index / 2u] |= std::uint64_t{value} << ((index % 2u) * 32u);
                }
                break;
            case kind::slw:
                for (unsigned index = 0u; index < 2u; ++index)
                {
                    const auto bits = (banks[index * 2u + 1u] << 32u) | (banks[index * 2u] & 0xffffffffULL);
                    const auto value = std::bit_cast<std::int64_t>(bits);
                    destination[index] = static_cast<std::uint64_t>(std::clamp(value,
                        std::int64_t{-2147483648LL}, std::int64_t{2147483647LL}));
                }
                break;
            case kind::lh:
            case kind::sh:
                for (unsigned index = 0u; index < 8u; ++index)
                {
                    const auto value = static_cast<std::uint32_t>(banks[index / 2u] >> ((index % 2u) * 32u));
                    const auto half = op.kind == kind::lh ? static_cast<std::uint16_t>(value) :
                        static_cast<std::uint16_t>(std::clamp(signed_word(value), std::int64_t{-32768}, std::int64_t{32767}));
                    destination[index / 4u] |= std::uint64_t{half} << ((index % 4u) * 16u);
                }
                break;
            case kind::write_lw:
                {
                    const std::array<std::uint64_t*, 4> outputs{&expected.m_lo, &expected.m_hi, &expected.m_lo1, &expected.m_hi1};
                    for (unsigned index = 0u; index < 4u; ++index)
                    {
                        const auto value = static_cast<std::uint32_t>(source[index / 2u] >> ((index % 2u) * 32u));
                        *outputs[index] = (banks[index] & 0xffffffff00000000ULL) | value;
                    }
                }
                break;
            }
            if (regs.rd != 0u)
            {
                expected.m_gpr[regs.rd] = {destination[0], destination[1]};
            }
            cpu = initial;
            const auto function = scalar_native::find(word);
            constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
            if (function == nullptr || function(&cpu, nullptr) != dispatch || cpu.m_pc != entry_pc + 4u ||
                cpu.m_exit_reason != dispatch || !same_hilo_state(cpu, expected))
            {
                std::fprintf(stderr, "Packed bank native mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#endif
            return true;
        };
        for (unsigned a = 0u; a < 16u; ++a)
        {
            for (unsigned b = 0u; b < 16u; ++b)
            {
                std::array<std::uint64_t, 4> banks{};
                for (unsigned index = 0u; index < 4u; ++index)
                {
                    banks[index] = std::uint64_t{bank_edges[(a + index * 3u) % 16u]} |
                        (std::uint64_t{bank_edges[(b + index * 5u) % 16u]} << 32u);
                }
                // In SLW the low words of adjacent banks form a signed 64-bit pair.
                // Sweep all low/high edge pairs while retaining unrelated upper words.
                if (op.selector == 0x700000b0u)
                {
                    banks[1] = (banks[1] & 0xffffffff00000000ULL) | bank_edges[b];
                    banks[3] = (banks[3] & 0xffffffff00000000ULL) | bank_edges[(b + 7u) % 16u];
                }
                if (!compare(banks, {banks[3], banks[0]}, false))
                {
                    return false;
                }
                ++directed;
            }
        }
        for (unsigned index = 0u; index < 256u; ++index)
        {
            const std::array<std::uint64_t, 4> banks{next_value(seed), next_value(seed), next_value(seed), next_value(seed)};
            const ee_reference::s_integer_gpr operand{next_value(seed), next_value(seed)};
            if (!compare(banks, operand, false))
            {
                return false;
            }
            ++randomized;
        }
        if (!compare({0x1234567880000000ULL, 0xabcdef01ffffffffULL, 0xfedcba987fffffffULL,
            0x9876543200000000ULL}, {0xabcdef1234567890ULL, 0x1122334455667788ULL}, true))
        {
            return false;
        }
        ++zero_controls;
        return true;
    });
    std::printf("packed_bank words=%zu directed=%zu random=%zu zero_controls=%zu\n",
        words, directed, randomized, zero_controls);
    return ok && words == 30u && directed == 7680u && randomized == 7680u && zero_controls == 30u;
}
}
