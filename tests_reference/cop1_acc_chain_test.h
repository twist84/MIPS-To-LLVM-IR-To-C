#pragma once

#include "cop1_acc_chain_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_acc_chains()
{
    using namespace cop1_acc_chain_corpus;
    using local_status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 4> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    std::uint64_t seed = 0x4c1e8256b9a70fd3ULL;
    std::size_t prefixes = 0u, native_prefixes = 0u, native_retirements = 0u;
    std::size_t cop1_steps = 0u, barriers = 0u;
    for (unsigned chain_index = 0u; chain_index < chains.size(); ++chain_index)
    {
        const auto& chain = chains[chain_index];
        for (const auto flags : flag_words)
        {
            ee::s_ee_cpu_state initial{};
            initial.m_pc = entry_pc;
            initial.m_cop0[12] = 0x20000000u;
            initial.m_cop0[4] = 0x12345670u;
            initial.m_cop0[14] = 0x00123400u;
            initial.m_fcsr = flags;
            initial.m_fpu_acc = chain.acc;
            initial.m_fpu_acc_overflow = chain.latch;
            initial.m_hi = next_value(seed);
            initial.m_lo = next_value(seed);
            initial.m_hi1 = next_value(seed);
            initial.m_lo1 = next_value(seed);
            initial.m_sa = static_cast<std::uint32_t>(next_value(seed)) & 127u;
            ee_reference::s_cop1_local_state reference{};
            reference.revision = 0x30u;
            reference.acc = chain.acc;
            reference.acc_overflow = chain.latch != 0u;
            reference.fcr31 = flags;
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
                initial.m_fpr[reg] = next_value(seed);
                if (reg < source_bits.size())
                {
                    initial.m_fpr[reg] = (initial.m_fpr[reg] & 0xffffffff00000000ULL) | source_bits[reg];
                }
                reference.fpr[reg] = static_cast<std::uint32_t>(initial.m_fpr[reg]);
            }
            initial.m_gpr[0] = {};
            auto expected = initial;
            for (unsigned step_index = 0u; step_index < chain.length; ++step_index)
            {
                const auto& step = chain.steps[step_index];
                const auto pc = entry_pc + step_index * 4u;
                if (ee::decode(pc, step.word).valid != ee::e_ee_valid::VALID)
                {
                    return false;
                }
                if (step.destination == no_destination)
                {
                    // The zero word is a deliberately scoped integer NOP;
                    // no COP1 candidate retirement is claimed for it.
                    if (step.word != 0u)
                    {
                        return false;
                    }
                    ++barriers;
                }
                else
                {
                    const auto retired = ee_reference::retire_cop1_candidate(reference, step.word, true);
                    if (retired.status != local_status::completed || retired.gpr || retired.branch)
                    {
                        return false;
                    }
                    if (step.destination == acc_destination)
                    {
                        expected.m_fpu_acc = step.bits;
                        expected.m_fpu_acc_overflow = (step.cause & 0x8000u) != 0u ? 1u : 0u;
                    }
                    else
                    {
                        expected.m_fpr[step.destination] = step.bits;
                    }
                    expected.m_fcsr = (expected.m_fcsr & ~0xc000u) | step.cause |
                        (step.cause >> 11u) | step.product_sticky;
                    ++cop1_steps;
                }
                if (reference.revision != 0x30u || reference.acc != expected.m_fpu_acc ||
                    reference.acc_overflow != (expected.m_fpu_acc_overflow != 0u) ||
                    reference.fcr31 != expected.m_fcsr)
                {
                    std::fprintf(stderr, "COP1 chain reference state mismatch chain=%u prefix=%u\n",
                        chain_index, step_index + 1u);
                    return false;
                }
                for (unsigned reg = 0u; reg < 32u; ++reg)
                {
                    if (reference.fpr[reg] != static_cast<std::uint32_t>(expected.m_fpr[reg]))
                    {
                        return false;
                    }
                }
                ++prefixes;
#ifdef EE_REFERENCE_NATIVE_SCALAR
                // Each prefix runs as a single actual lifted function,
                // from the original state, not as separate dispatches.
                auto cpu = initial;
                const auto function = scalar_native::find_acc_chain(chain_index, step_index + 1u);
                constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                if (function == nullptr || function(&cpu, nullptr) != dispatch ||
                    cpu.m_pc != pc + 4u || cpu.m_exit_reason != dispatch ||
                    !same_cop1_storage(cpu, expected))
                {
                    std::fprintf(stderr, "COP1 chain native mismatch chain=%u prefix=%u pc=%08x acc=%08x expected_acc=%08x latch=%u expected_latch=%u flags=%08x expected_flags=%08x\n",
                        chain_index, step_index + 1u, static_cast<unsigned>(cpu.m_pc),
                        static_cast<unsigned>(cpu.m_fpu_acc), static_cast<unsigned>(expected.m_fpu_acc),
                        static_cast<unsigned>(cpu.m_fpu_acc_overflow), static_cast<unsigned>(expected.m_fpu_acc_overflow),
                        static_cast<unsigned>(cpu.m_fcsr), static_cast<unsigned>(expected.m_fcsr));
                    return false;
                }
                ++native_prefixes;
                native_retirements += step_index + 1u;
#endif
            }
        }
    }
    std::printf("cop1_acc_chain chains=%zu prefixes=%zu cop1_steps=%zu nop_barriers=%zu native_prefixes=%zu native_retirements=%zu\n",
        chains.size(), prefixes, cop1_steps, barriers, native_prefixes, native_retirements);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 100u, expected_retirements = 260u;
#else
    constexpr std::size_t expected_native = 0u, expected_retirements = 0u;
#endif
    return prefixes == 100u && cop1_steps == 96u && barriers == 4u &&
        native_prefixes == expected_native && native_retirements == expected_retirements;
}
}
