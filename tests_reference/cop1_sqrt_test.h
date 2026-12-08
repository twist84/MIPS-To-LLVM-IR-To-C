#pragma once

#include "cop1_sqrt_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_sqrt(ee::ee_memory& memory)
{
    using local_status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 4> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    std::uint64_t seed = 0x3c5fa7682b190ed4ULL;
    std::size_t words = 0u, refusals = 0u, controls = 0u, native_cases = 0u;
    std::size_t cases[2][3]{};
    const bool ok = cop1_sqrt_corpus::visit([&](const auto& regs, std::uint32_t word)
    {
        if (ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID)
        {
            return false;
        }
        ++words;
        const bool alias = regs.fs != 0u;
        const auto canonical_word = word & ~0x0000f800u;
        ee_reference::s_cop1_local_state disabled{};
        const auto disabled_before = disabled;
        const auto unavailable = ee_reference::retire_cop1_candidate(disabled, word, false);
        if (unavailable.status != local_status::unusable || unavailable.gpr || unavailable.branch ||
            disabled != disabled_before)
        {
            return false;
        }
        ++controls;
        for (const auto& pair : cop1_sqrt_corpus::operands)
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
                // FT is the sole operand; leave FS and all other slots independently seeded.
                initial.m_fpr[regs.ft] = (initial.m_fpr[regs.ft] & 0xffffffff00000000ULL) | pair.value;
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
                    reference.revision != prior.revision)
                {
                    return false;
                }
                const auto reference_bits = reference.fpr[regs.fd];
                auto expected = initial;
                expected.m_fpr[regs.fd] = reference_bits;
                expected.m_fcsr = reference.fcr31;
                for (unsigned reg = 0u; reg < 32u; ++reg)
                {
                    if (static_cast<std::uint32_t>(expected.m_fpr[reg]) != reference.fpr[reg])
                    {
                        return false;
                    }
                }
                if (reference_bits != pair.reference_bits ||
                    reference.fcr31 != ee_reference::specified_fpu_flags(initial.m_fcsr, 0x30000u, pair.reference_cause))
                {
                    std::fprintf(stderr, "COP1 SQRT reference ledger mismatch word=%08x ft=%08x actual=%08x expected=%08x\n",
                        static_cast<unsigned>(word), static_cast<unsigned>(pair.value),
                        static_cast<unsigned>(reference_bits), static_cast<unsigned>(pair.reference_bits));
                    return false;
                }
                // Keep result and cause differences explicit, not normalized away.
                expected.m_fpr[regs.fd] = pair.production_bits;
                expected.m_fcsr = (initial.m_fcsr & ~0x30000u) | pair.production_cause |
                    (pair.production_cause >> 11u);
                if ((expected.m_fcsr & ~0x00030060u) != (initial.m_fcsr & ~0x00030060u) ||
                    (expected.m_fcsr & initial.m_fcsr & 0x60u) != (initial.m_fcsr & 0x60u))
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
                    return false;
                }
                ++refusals;
#ifdef EE_REFERENCE_NATIVE_SCALAR
                cpu = initial;
                const auto function = scalar_native::find(word);
                constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                if (function == nullptr || function(&cpu, nullptr) != dispatch ||
                    cpu.m_pc != entry_pc + 4u || cpu.m_exit_reason != dispatch ||
                    !same_cop1_storage(cpu, expected))
                {
                    std::fprintf(stderr, "COP1 sqrt mismatch word=%08x ft=%08x actual=%08x reference=%08x expected_production=%08x actual_fcsr=%08x expected_fcsr=%08x\n",
                        static_cast<unsigned>(word), static_cast<unsigned>(pair.value),
                        static_cast<unsigned>(cpu.m_fpr[regs.fd]), static_cast<unsigned>(reference_bits),
                        static_cast<unsigned>(expected.m_fpr[regs.fd]), static_cast<unsigned>(cpu.m_fcsr),
                        static_cast<unsigned>(expected.m_fcsr));
                    return false;
                }
                ++native_cases;
#endif
                const auto category = pair.reference_bits != pair.production_bits ? 1u :
                    pair.reference_cause != pair.production_cause ? 2u : 0u;
                ++cases[alias ? 1u : 0u][category];
            }
        }
        return true;
    });
    std::printf("cop1_sqrt words=%zu match=%zu precision=%zu invalid_policy=%zu alias_match=%zu alias_precision=%zu alias_invalid=%zu callback_refusals=%zu controls=%zu native=%zu\n",
        words, cases[0][0], cases[0][1], cases[0][2], cases[1][0], cases[1][1], cases[1][2],
        refusals, controls, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 2064u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return ok && words == 6u && controls == 6u && refusals == 2064u &&
        cases[0][0] == 1340u && cases[0][1] == 320u && cases[0][2] == 60u &&
        cases[1][0] == 268u && cases[1][1] == 64u && cases[1][2] == 12u &&
        native_cases == expected_native;
}
}
