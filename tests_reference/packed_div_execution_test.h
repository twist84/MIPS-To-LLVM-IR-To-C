#pragma once

#include "packed_div_corpus.h"
#include <ee_reference/primary_constraints.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_packed_div(ee::ee_memory& memory)
{
    // Mixed word lanes include signed extremes and halfword divisor boundaries.
    constexpr std::array<std::uint32_t, 16> div_edges{0u, 1u, 0x7ffeu, 0x7fffu, 0x8000u,
        0x8001u, 0xffff7fffu, 0xffff8000u, 0xffff8001u, 0xfffffffeu, 0xffffffffu,
        0x7ffffffeu, 0x7fffffffu, 0x80000000u, 0x80000001u, 0x12345678u};
    std::uint64_t seed = 0xda74826c9f31be05ULL;
    std::size_t words = 0u, directed = 0u, randomized = 0u, zero_controls = 0u;
    std::size_t ordinary_lanes = 0u, zero_lanes = 0u, overflow_lanes = 0u;
    const bool ok = packed_div_corpus::visit([&](const auto& op, const auto& regs, std::uint32_t word)
    {
        const auto decoded = ee_reference::decode_ee(word);
        if (!decoded.instruction || decoded.status != ee_reference::e_selector_status::recognized ||
            decoded.instruction->name != op.name || ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID ||
            ee_reference::specified_encoding_fields(*decoded.instruction, word) != ee_reference::e_spec_constraint::matches)
        {
            std::fprintf(stderr, "Packed division decode mismatch %08x\n", static_cast<unsigned>(word));
            return false;
        }
        ++words;
        const auto compare = [&](const ee_reference::s_integer_gpr& lhs_input,
            const ee_reference::s_integer_gpr& rhs_input, bool dirty_zero)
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
                initial.m_gpr[regs.rs] = {lhs_input[0], lhs_input[1]};
            }
            if (regs.rt != 0u && regs.rt != regs.rs)
            {
                initial.m_gpr[regs.rt] = {rhs_input[0], rhs_input[1]};
            }
            initial.m_lo = next_value(seed);
            initial.m_hi = next_value(seed);
            initial.m_lo1 = next_value(seed);
            initial.m_hi1 = next_value(seed);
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
                std::fprintf(stderr, "Packed division callback mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
            auto expected = initial;
            const auto lhs = reference.read(regs.rs);
            const auto rhs = reference.read(regs.rt);
            const auto half = static_cast<std::uint32_t>(rhs[0] & 0xffffu);
            const auto broadcast_divisor = static_cast<std::int64_t>(half) - ((half & 0x8000u) != 0u ? 65536LL : 0LL);
            std::array<std::uint64_t, 2> quotients{}, remainders{};
            for (unsigned lane = 0u; lane < (op.broadcast ? 4u : 2u); ++lane)
            {
                const unsigned limb = op.broadcast ? lane / 2u : lane;
                const unsigned shift = op.broadcast ? (lane % 2u) * 32u : 0u;
                const auto numerator = static_cast<std::uint32_t>(lhs[limb] >> shift);
                const auto divisor = static_cast<std::uint32_t>(rhs[limb]);
                const auto x = op.unsigned_operands ? static_cast<std::int64_t>(numerator) : signed_word(numerator);
                const auto y = op.broadcast ? broadcast_divisor :
                    op.unsigned_operands ? static_cast<std::int64_t>(divisor) : signed_word(divisor);
                std::uint32_t q = 0u, rem = 0u;
                if (y == 0)
                {
                    // Deterministic production policy, not a mathematical or hardware guarantee.
                    q = x < 0 ? 1u : 0xffffffffu;
                    rem = numerator;
                    ++zero_lanes;
                }
                else
                {
                    if (!op.unsigned_operands && x == -2147483648LL && y == -1)
                    {
                        ++overflow_lanes;
                    }
                    else
                    {
                        ++ordinary_lanes;
                    }
                    q = static_cast<std::uint32_t>(x / y);
                    rem = static_cast<std::uint32_t>(x % y);
                }
                if (op.broadcast)
                {
                    quotients[limb] |= std::uint64_t{q} << shift;
                    remainders[limb] |= std::uint64_t{rem} << shift;
                }
                else
                {
                    quotients[limb] = static_cast<std::uint64_t>(signed_word(q));
                    remainders[limb] = static_cast<std::uint64_t>(signed_word(rem));
                }
            }
            expected.m_lo = quotients[0];
            expected.m_lo1 = quotients[1];
            expected.m_hi = remainders[0];
            expected.m_hi1 = remainders[1];
#ifdef EE_REFERENCE_NATIVE_SCALAR
            cpu = initial;
            const auto function = scalar_native::find(word);
            constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
            if (function == nullptr || function(&cpu, nullptr) != dispatch || cpu.m_pc != entry_pc + 4u ||
                cpu.m_exit_reason != dispatch || !same_hilo_state(cpu, expected))
            {
                std::fprintf(stderr, "Packed division native mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#else
            (void)expected;
#endif
            return true;
        };
        const auto operand = [&](unsigned index, unsigned stride)
        {
            ee_reference::s_integer_gpr value{};
            for (unsigned lane = 0u; lane < 4u; ++lane)
            {
                value[lane / 2u] |= std::uint64_t{div_edges[(index + lane * stride) % 16u]} << ((lane % 2u) * 32u);
            }
            return value;
        };
        for (unsigned a = 0u; a < 16u; ++a)
        {
            for (unsigned b = 0u; b < 16u; ++b)
            {
                if (!compare(operand(a, 3u), operand(b, 5u), false))
                {
                    return false;
                }
                ++directed;
            }
        }
        for (unsigned index = 0u; index < 256u; ++index)
        {
            const ee_reference::s_integer_gpr a{next_value(seed), next_value(seed)}, b{next_value(seed), next_value(seed)};
            if (!compare(a, b, false))
            {
                return false;
            }
            ++randomized;
        }
        if (!compare(operand(13u, 3u), operand(10u, 5u), true))
        {
            return false;
        }
        ++zero_controls;
        return true;
    });
    std::printf("packed_div words=%zu directed=%zu random=%zu zero_controls=%zu ordinary_lanes=%zu zero_policy_lanes=%zu overflow_policy_lanes=%zu\n",
        words, directed, randomized, zero_controls, ordinary_lanes, zero_lanes, overflow_lanes);
    return ok && words == 15u && directed == 3840u && randomized == 3840u && zero_controls == 15u &&
        ordinary_lanes == 11704u && zero_lanes == 8788u && overflow_lanes == 28u;
}
}
