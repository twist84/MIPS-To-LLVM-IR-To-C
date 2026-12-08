#pragma once

#include "packed_half_corpus.h"
#include <ee_reference/primary_constraints.hpp>
#include "ee_decoder.h"

namespace
{
using t_half_limbs = ee_reference::s_integer_gpr;

constexpr t_half_limbs packed_half_operand(unsigned index, unsigned stride)
{
    constexpr std::array<std::uint16_t, 16> values{0u, 1u, 2u, 0x7ffeu, 0x7fffu,
        0x8000u, 0x8001u, 0xfffeu, 0xffffu, 0x5555u, 0xaaaau, 0x1234u,
        0xfedcu, 0x4000u, 0xc000u, 0x0100u};
    t_half_limbs result{};
    for (unsigned lane = 0u; lane < 8u; ++lane)
    {
        result[lane / 4u] |= std::uint64_t{values[(index + lane * stride) % values.size()]} << ((lane % 4u) * 16u);
    }
    return result;
}

bool compare_packed_half(ee::ee_memory& memory)
{
#ifdef EE_REFERENCE_NATIVE_SCALAR
    using kind = packed_half_corpus::e_kind;
#endif
    constexpr std::array<std::uint64_t, 4> accumulators{0u, 0xffffffffffffffffULL,
        0x7fffffffffffffffULL, 0x8000000000000000ULL};
    std::uint64_t seed = 0xde89a62cf537b401ULL;
    std::size_t words = 0u, directed = 0u, randomized = 0u, zero_controls = 0u;
    const auto ok = packed_half_corpus::visit([&](const auto& op, const auto& regs, std::uint32_t word)
    {
        const auto decoded = ee_reference::decode_ee(word);
        if (!decoded.instruction || decoded.status != ee_reference::e_selector_status::recognized ||
            decoded.instruction->name != op.name || ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID ||
            ee_reference::specified_encoding_fields(*decoded.instruction, word) != ee_reference::e_spec_constraint::matches)
        {
            std::fprintf(stderr, "Packed halfword decode mismatch %08x\n", static_cast<unsigned>(word));
            return false;
        }
        ++words;
        const auto compare = [&](const t_half_limbs& a, const t_half_limbs& b,
            const std::array<std::uint64_t, 4>& accumulator, bool dirty_zero)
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
            initial.m_lo = accumulator[0];
            initial.m_hi = accumulator[1];
            initial.m_lo1 = accumulator[2];
            initial.m_hi1 = accumulator[3];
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
                std::fprintf(stderr, "Packed halfword callback mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            // Source-inspected model: horizontal upper words are implementation
            // policy, not architecturally guaranteed for unmeasured operands.
            auto expected = initial;
            const auto lhs = reference.read(regs.rs);
            const auto rhs = reference.read(regs.rt);
            const auto signed_half = [](std::uint64_t limb, unsigned shift)
            {
                const auto bits = static_cast<std::uint32_t>((limb >> shift) & 0xffffu);
                return static_cast<std::int64_t>(bits) - ((bits & 0x8000u) != 0u ? 65536LL : 0LL);
            };
            std::array<std::uint32_t, 8> products{};
            for (unsigned lane = 0u; lane < 8u; ++lane)
            {
                const auto shift = (lane % 4u) * 16u;
                products[lane] = static_cast<std::uint32_t>(signed_half(lhs[lane / 4u], shift) *
                    signed_half(rhs[lane / 4u], shift));
            }
            t_half_limbs destination{};
            const std::array<std::uint64_t*, 4> banks{&expected.m_lo, &expected.m_hi, &expected.m_lo1, &expected.m_hi1};
            for (unsigned bank_index = 0u; bank_index < 4u; ++bank_index)
            {
                auto low = products[bank_index * 2u];
                auto high = products[bank_index * 2u + 1u];
                const auto prior_low = static_cast<std::uint32_t>(accumulator[bank_index]);
                const auto prior_high = static_cast<std::uint32_t>(accumulator[bank_index] >> 32u);
                switch (op.kind)
                {
                case kind::add:
                    low = prior_low + low;
                    high = prior_high + high;
                    break;
                case kind::subtract:
                    low = prior_low - low;
                    high = prior_high - high;
                    break;
                case kind::horizontal_add:
                    low += high;
                    break;
                case kind::horizontal_subtract:
                    low = high - low;
                    high = ~high;
                    break;
                case kind::multiply:
                    break;
                }
                *banks[bank_index] = std::uint64_t{low} | (std::uint64_t{high} << 32u);
                destination[bank_index / 2u] |= std::uint64_t{low} << ((bank_index % 2u) * 32u);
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
                std::fprintf(stderr, "Packed halfword native mismatch %08x\n", static_cast<unsigned>(word));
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
                    if (!compare(packed_half_operand(a, 3u), packed_half_operand(b, 5u),
                        {accumulators[acc], accumulators[(acc + 1u) % 4u],
                         accumulators[(acc + 2u) % 4u], accumulators[(acc + 3u) % 4u]}, false))
                    {
                        return false;
                    }
                    ++directed;
                }
            }
        }
        for (unsigned index = 0u; index < 256u; ++index)
        {
            const t_half_limbs a{next_value(seed), next_value(seed)}, b{next_value(seed), next_value(seed)};
            const std::array<std::uint64_t, 4> accumulator{next_value(seed), next_value(seed), next_value(seed), next_value(seed)};
            if (!compare(a, b, accumulator, false))
            {
                return false;
            }
            ++randomized;
        }
        if (!compare(packed_half_operand(9u, 3u), packed_half_operand(12u, 5u),
            {accumulators[1], accumulators[3], accumulators[0], accumulators[2]}, true))
        {
            return false;
        }
        ++zero_controls;
        return true;
    });
    std::printf("packed_half words=%zu directed=%zu random=%zu zero_controls=%zu\n",
        words, directed, randomized, zero_controls);
    return ok && words == 60u && directed == 61440u && randomized == 15360u && zero_controls == 60u;
}
}
