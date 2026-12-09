#pragma once

#include "cop1_flags_chain_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_flags_chains()
{
    namespace corpus = cop1_flags_chain_corpus;
    using status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 6> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u, 0u, 0xffffffffu
    };
    std::uint64_t seed = 0x2da9e31f4b6c8705ULL;
    std::size_t prefixes = 0u, reads = 0u, writes = 0u, raw_differences = 0u;
    std::size_t native_prefixes = 0u, native_slots = 0u;
    for (unsigned chain_index = 0u; chain_index < corpus::chains.size(); ++chain_index)
    {
        const auto& chain = corpus::chains[chain_index];
        for (const auto flags : flag_words)
        {
            ee::s_ee_cpu_state initial{};
            initial.m_pc = entry_pc;
            initial.m_cop0[12] = 0x20000000u;
            initial.m_cop0[4] = 0x12345670u;
            initial.m_cop0[14] = 0x00123400u;
            initial.m_fcsr = flags;
            initial.m_fpu_acc = 0xffffffffu;
            initial.m_fpu_acc_overflow = 1u;
            initial.m_hi = next_value(seed);
            initial.m_lo = next_value(seed);
            initial.m_hi1 = next_value(seed);
            initial.m_lo1 = next_value(seed);
            initial.m_sa = static_cast<std::uint32_t>(next_value(seed)) & 127u;
            ee_reference::s_cop1_local_state reference{};
            reference.revision = 0x30u;
            reference.acc = initial.m_fpu_acc;
            reference.acc_overflow = true;
            reference.fcr31 = ee_reference::specified_fcr31_readback(flags);
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
                initial.m_fpr[reg] = next_value(seed);
                if (reg < corpus::source_bits.size())
                {
                    initial.m_fpr[reg] = (initial.m_fpr[reg] & 0xffffffff00000000ULL) | corpus::source_bits[reg];
                }
                reference.fpr[reg] = static_cast<std::uint32_t>(initial.m_fpr[reg]);
            }
            initial.m_gpr[0] = {};
            initial.m_gpr[11].m_lo = 0xdeadbeefffffffffULL;
            initial.m_gpr[12].m_lo = 0x1234567800010020ULL;
            auto expected = initial;
            for (unsigned step_index = 0u; step_index < corpus::max_steps; ++step_index)
            {
                const auto& step = chain.steps[step_index];
                const auto pc = entry_pc + step_index * 4u;
                if (ee::decode(pc, step.word).valid != ee::e_ee_valid::VALID)
                {
                    return false;
                }
                const auto format = (step.word >> 21u) & 31u;
                const auto rt = (step.word >> 16u) & 31u;
                const auto retired = ee_reference::retire_cop1_candidate(reference, step.word, true,
                    expected.m_gpr[rt].m_lo);
                if (retired.status != status::completed || retired.branch)
                {
                    return false;
                }
                if (format == 2u)
                {
                    const auto readback = ee_reference::specified_fcr31_readback(expected.m_fcsr);
                    if (!retired.gpr || retired.gpr->index != rt || retired.gpr->low64 != readback)
                    {
                        return false;
                    }
                    expected.m_gpr[rt].m_lo = readback;
                    ++reads;
                }
                else
                {
                    if (retired.gpr)
                    {
                        return false;
                    }
                    expected.m_fcsr = (expected.m_fcsr & ~step.clear_flags) | step.set_flags;
                    if (step.fpr != corpus::no_fpr)
                    {
                        expected.m_fpr[step.fpr] = step.bits;
                    }
                    if (format == 6u)
                    {
                        ++writes;
                    }
                }
                if (reference.revision != 0x30u || reference.acc != initial.m_fpu_acc ||
                    reference.acc_overflow != true ||
                    reference.fcr31 != ee_reference::specified_fcr31_readback(expected.m_fcsr))
                {
                    std::fprintf(stderr, "COP1 flags reference mismatch chain=%u prefix=%u\n",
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
                if (expected.m_fcsr != reference.fcr31)
                {
                    ++raw_differences;
                }
#ifdef EE_REFERENCE_NATIVE_SCALAR
                auto cpu = initial;
                const auto function = scalar_native::find_flags_chain(chain_index, step_index + 1u);
                constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                if (function == nullptr || function(&cpu, nullptr) != dispatch ||
                    cpu.m_pc != pc + 4u || cpu.m_exit_reason != dispatch ||
                    !same_cop1_storage(cpu, expected))
                {
                    std::fprintf(stderr, "COP1 flags native mismatch chain=%u prefix=%u actual=%08x expected=%08x\n",
                        chain_index, step_index + 1u, static_cast<unsigned>(cpu.m_fcsr),
                        static_cast<unsigned>(expected.m_fcsr));
                    return false;
                }
                ++native_prefixes;
                native_slots += step_index + 1u;
#endif
            }
        }
    }
    std::printf("cop1_flags_chain chains=%zu prefixes=%zu reads=%zu writes=%zu raw_storage=%zu native_prefixes=%zu native_slots=%zu\n",
        corpus::chains.size(), prefixes, reads, writes, raw_differences, native_prefixes, native_slots);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 144u, expected_slots = 504u;
#else
    constexpr std::size_t expected_native = 0u, expected_slots = 0u;
#endif
    return prefixes == 144u && reads == 48u && writes == 18u && raw_differences == 30u &&
        native_prefixes == expected_native && native_slots == expected_slots;
}
}
