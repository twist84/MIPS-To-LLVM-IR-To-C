#pragma once

#include "cop1_convert_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_conversions(ee::ee_memory& memory)
{
    using local_status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 6> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u, 0u, 0xffffffffu
    };
    std::uint64_t seed = 0x9aee2d8630bd91b7ULL;
    std::size_t words = 0u, controls = 0u, refusals = 0u, native_cases = 0u;
    // Dimensions: conversion direction, encoding policy, backing policy.
    std::size_t cases[2][2][2]{};
    const bool ok = cop1_convert_corpus::visit([&](bool from_integer, const auto& regs, std::uint32_t word)
    {
        const bool alias = regs.ft != 0u;
        const auto canonical_word = word & ~0x001f0000u;
        if (ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID)
        {
            return false;
        }
        ++words;
        ee_reference::s_cop1_local_state disabled{};
        const auto disabled_before = disabled;
        const auto unavailable = ee_reference::retire_cop1_candidate(disabled, word, false);
        if (unavailable.status != local_status::unusable || unavailable.gpr || unavailable.branch ||
            disabled != disabled_before)
        {
            return false;
        }
        ++controls;
        return cop1_convert_corpus::visit_values(from_integer, [&](std::uint32_t value)
        {
            for (std::size_t flag_index = 0u; flag_index < flag_words.size(); ++flag_index)
            {
                ee::s_ee_cpu_state initial{};
                initial.m_pc = entry_pc;
                initial.m_cop0[12] = 0x20000000u;
                initial.m_cop0[4] = 0x12345670u;
                initial.m_cop0[14] = 0x00123400u;
                initial.m_fcsr = flag_words[flag_index];
                initial.m_fpu_acc = 0x7fffffffu;
                initial.m_fpu_acc_overflow = static_cast<std::uint32_t>(flag_index & 1u);
                initial.m_hi = next_value(seed);
                initial.m_lo = next_value(seed);
                initial.m_hi1 = next_value(seed);
                initial.m_lo1 = next_value(seed);
                initial.m_sa = static_cast<std::uint32_t>(next_value(seed)) & 127u;
                for (unsigned reg = 0u; reg < 32u; ++reg)
                {
                    initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
                    initial.m_fpr[reg] = next_value(seed);
                }
                initial.m_gpr[0] = {};
                initial.m_fpr[regs.fs] = (initial.m_fpr[regs.fs] & 0xffffffff00000000ULL) | value;
                ee_reference::s_cop1_local_state reference{};
                reference.revision = 0x30u;
                reference.acc = initial.m_fpu_acc;
                reference.acc_overflow = initial.m_fpu_acc_overflow != 0u;
                reference.fcr31 = initial.m_fcsr;
                for (unsigned reg = 0u; reg < 32u; ++reg)
                {
                    reference.fpr[reg] = static_cast<std::uint32_t>(initial.m_fpr[reg]);
                }
                const auto prior = reference;
                if (alias)
                {
                    // Production admits ignored FT. Keep reference rejection
                    // explicit and compare only the canonical word's result.
                    const auto rejected = ee_reference::retire_cop1_candidate(reference, word, true);
                    if (rejected.status != local_status::invalid_fields || rejected.gpr ||
                        rejected.branch || reference != prior)
                    {
                        return false;
                    }
                }
                const auto retired = ee_reference::retire_cop1_candidate(reference, canonical_word, true);
                if (retired.status != local_status::completed || retired.gpr || retired.branch ||
                    reference.acc != prior.acc || reference.acc_overflow != prior.acc_overflow ||
                    reference.revision != prior.revision ||
                    reference.fcr31 != ee_reference::specified_fcr31_readback(initial.m_fcsr))
                {
                    return false;
                }
                auto expected = initial;
                expected.m_fpr[regs.fd] = reference.fpr[regs.fd];
                for (unsigned reg = 0u; reg < 32u; ++reg)
                {
                    if (static_cast<std::uint32_t>(expected.m_fpr[reg]) != reference.fpr[reg])
                    {
                        return false;
                    }
                }
                const bool storage_difference = flag_index >= 4u;
                // Both conversions preserve every raw production FCSR bit.
                if ((expected.m_fcsr != reference.fcr31) != storage_difference)
                {
                    return false;
                }
                auto cpu = initial;
                memory.write32(entry_pc, word);
                const auto execution = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 2u);
                if (execution.m_result != ee::e_ee_ram_result::UNSUPPORTED || execution.m_instructions != 0u ||
                    execution.m_pc != entry_pc || cpu.m_pc != entry_pc || execution.m_opcode != word ||
                    execution.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                    cpu.m_exit_reason != initial.m_exit_reason || !same_cop1_storage(cpu, initial))
                {
                    std::fprintf(stderr, "COP1 conversion callback refusal mismatch %08x\n", static_cast<unsigned>(word));
                    return false;
                }
                ++refusals;
#ifdef EE_REFERENCE_NATIVE_SCALAR
                cpu = initial;
                const auto function = scalar_native::find(word);
                constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                if (function == nullptr || function(&cpu, nullptr) != dispatch ||
                    cpu.m_pc != entry_pc + 4u || cpu.m_exit_reason != dispatch ||
                    !same_cop1_storage(cpu, expected) ||
                    ee_reference::specified_fcr31_readback(cpu.m_fcsr) != reference.fcr31)
                {
                    std::fprintf(stderr, "COP1 conversion mismatch word=%08x input=%08x actual=%08x reference=%08x actual_fcsr=%08x prior_fcsr=%08x\n",
                        static_cast<unsigned>(word), static_cast<unsigned>(value),
                        static_cast<unsigned>(cpu.m_fpr[regs.fd]), static_cast<unsigned>(reference.fpr[regs.fd]),
                        static_cast<unsigned>(cpu.m_fcsr), static_cast<unsigned>(initial.m_fcsr));
                    return false;
                }
                ++native_cases;
#endif
                ++cases[from_integer ? 0u : 1u][alias ? 1u : 0u][storage_difference ? 1u : 0u];
            }
            return true;
        });
    });
    std::printf("cop1_convert words=%zu sw=%zu ws=%zu sw_storage=%zu ws_storage=%zu sw_alias=%zu ws_alias=%zu sw_alias_storage=%zu ws_alias_storage=%zu callback_refusals=%zu controls=%zu native=%zu\n",
        words, cases[0][0][0], cases[1][0][0], cases[0][0][1], cases[1][0][1],
        cases[0][1][0], cases[1][1][0], cases[0][1][1], cases[1][1][1], refusals, controls, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 168192u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return ok && words == 12u && controls == 12u && refusals == 168192u &&
        cases[0][0][0] == 11520u && cases[1][0][0] == 81920u &&
        cases[0][0][1] == 5760u && cases[1][0][1] == 40960u &&
        cases[0][1][0] == 2304u && cases[1][1][0] == 16384u &&
        cases[0][1][1] == 1152u && cases[1][1][1] == 8192u &&
        native_cases == expected_native;
}
}
