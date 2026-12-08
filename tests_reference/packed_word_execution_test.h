#pragma once

#include "packed_word_corpus.h"
#include <ee_reference/primary_constraints.hpp>
#include "ee_decoder.h"

namespace
{
using t_word_limbs = ee_reference::s_integer_gpr;

constexpr t_word_limbs packed_word_operand(unsigned index, unsigned stride)
{
    constexpr std::array<std::uint32_t, 16> values{0u, 1u, 2u, 0x7fffu, 0x8000u,
        0xffffu, 0x10000u, 0x7ffffffeu, 0x7fffffffu, 0x80000000u, 0x80000001u,
        0xfffffffeu, 0xffffffffu, 0x55555555u, 0xaaaaaaaau, 0x12345678u};
    t_word_limbs result{};
    for (unsigned lane = 0u; lane < 4u; ++lane)
    {
        result[lane / 2u] |= std::uint64_t{values[(index + lane * stride) % values.size()]} << ((lane % 2u) * 32u);
    }
    return result;
}

bool compare_packed_word(ee::ee_memory& memory)
{
#ifdef EE_REFERENCE_NATIVE_SCALAR
    using kind = packed_word_corpus::e_kind;
#endif
    constexpr std::array<std::uint64_t, 4> accumulators{0u, 0xffffffffffffffffULL,
        0x7fffffffffffffffULL, 0x8000000000000000ULL};
    std::uint64_t seed = 0xde89a62cf537b401ULL;
    std::size_t words = 0u, directed = 0u, randomized = 0u, zero_controls = 0u;
    const auto ok = packed_word_corpus::visit([&](const auto& op, const auto& regs, std::uint32_t word)
    {
        const auto decoded = ee_reference::decode_ee(word);
        if (!decoded.instruction || decoded.status != ee_reference::e_selector_status::recognized ||
            decoded.instruction->name != op.name || ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID ||
            ee_reference::specified_encoding_fields(*decoded.instruction, word) != ee_reference::e_spec_constraint::matches)
        {
            std::fprintf(stderr, "Packed word decode mismatch %08x\n", static_cast<unsigned>(word));
            return false;
        }
        ++words;
        const auto compare = [&](const t_word_limbs& a, const t_word_limbs& b,
            const t_word_limbs& accumulator, bool dirty_zero)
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
            const auto bank = [&](std::uint32_t value)
            {
                return (next_value(seed) & 0xffffffff00000000ULL) | value;
            };
            initial.m_lo = bank(static_cast<std::uint32_t>(accumulator[0]));
            initial.m_hi = bank(static_cast<std::uint32_t>(accumulator[0] >> 32u));
            initial.m_lo1 = bank(static_cast<std::uint32_t>(accumulator[1]));
            initial.m_hi1 = bank(static_cast<std::uint32_t>(accumulator[1] >> 32u));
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
                std::fprintf(stderr, "Packed word callback mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            // The reference records a source-inspected bank model, not executable HI/LO semantics.
            auto expected = initial;
            const auto lhs = reference.read(regs.rs);
            const auto rhs = reference.read(regs.rt);
            t_word_limbs destination{};
            for (unsigned lane = 0u; lane < 2u; ++lane)
            {
                const auto x = static_cast<std::uint32_t>(lhs[lane]);
                const auto y = static_cast<std::uint32_t>(rhs[lane]);
                const auto product = op.unsigned_operands ? std::uint64_t{x} * y :
                    static_cast<std::uint64_t>(signed_word(x) * signed_word(y));
                auto value = product;
                if (op.kind == kind::add)
                {
                    value = accumulator[lane] + product;
                }
                else if (op.kind == kind::subtract)
                {
                    value = accumulator[lane] - product;
                }
                (lane == 0u ? expected.m_lo : expected.m_lo1) = static_cast<std::uint64_t>(signed_word(static_cast<std::uint32_t>(value)));
                (lane == 0u ? expected.m_hi : expected.m_hi1) = static_cast<std::uint64_t>(signed_word(static_cast<std::uint32_t>(value >> 32u)));
                destination[lane] = value;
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
                std::fprintf(stderr, "Packed word native mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#endif
            return true;
        };
        for (unsigned a = 0u; a < 16u; ++a)
        {
            for (unsigned b = 0u; b < 16u; ++b)
            {
                for (unsigned acc = 0u; acc < 4u; ++acc)
                {
                    if (!compare(packed_word_operand(a, 3u), packed_word_operand(b, 5u),
                        {accumulators[acc], accumulators[(acc + 1u) % 4u]}, false))
                    {
                        return false;
                    }
                    ++directed;
                }
            }
        }
        for (unsigned index = 0u; index < 256u; ++index)
        {
            const t_word_limbs a{next_value(seed), next_value(seed)}, b{next_value(seed), next_value(seed)};
            const t_word_limbs accumulator{next_value(seed), next_value(seed)};
            if (!compare(a, b, accumulator, false))
            {
                return false;
            }
            ++randomized;
        }
        if (!compare(packed_word_operand(9u, 3u), packed_word_operand(12u, 5u),
            {accumulators[1], accumulators[3]}, true))
        {
            return false;
        }
        ++zero_controls;
        return true;
    });
    std::printf("packed_word words=%zu directed=%zu random=%zu zero_controls=%zu\n",
        words, directed, randomized, zero_controls);
    return ok && words == 60u && directed == 61440u && randomized == 15360u && zero_controls == 60u;
}
}
