#pragma once

#include "cop1_mac_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_mac(ee::ee_memory& memory)
{
    using local_status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 4> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    std::uint64_t seed = 0x21ef96b38a57dc04ULL;
    std::size_t words = 0u, refusals = 0u, controls = 0u, native_cases = 0u;
    std::size_t cases[2][4]{}, controls_invalid = 0u, product_sticky_only = 0u;
    const bool ok = cop1_mac_corpus::visit([&](unsigned operation, const auto& regs, std::uint32_t word)
    {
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
        // A set latch with a nonmaximum ACC is outside the pinned
        // reference candidate contract. Check refusal without mutation,
        // not a production execution comparison.
        disabled.acc = 0x3f800000u;
        disabled.acc_overflow = true;
        const auto inconsistent = disabled;
        const auto rejected = ee_reference::retire_cop1_candidate(disabled, word, true);
        if (rejected.status != local_status::unsupported || rejected.gpr || rejected.branch ||
            disabled != inconsistent)
        {
            return false;
        }
        ++controls_invalid;
        for (const auto& pair : cop1_mac_corpus::operands)
        {
            if (pair.operation != operation || (regs.fs == regs.ft && pair.a != pair.b))
            {
                continue;
            }
            for (std::size_t flag_index = 0u; flag_index < flag_words.size(); ++flag_index)
            {
                ee::s_ee_cpu_state initial{};
                initial.m_pc = entry_pc;
                initial.m_cop0[12] = 0x20000000u;
                initial.m_cop0[4] = 0x12345670u;
                initial.m_cop0[14] = 0x00123400u;
                initial.m_fcsr = flag_words[flag_index];
                initial.m_fpu_acc = pair.acc;
                initial.m_fpu_acc_overflow = pair.latch;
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
                initial.m_fpr[regs.fs] = (initial.m_fpr[regs.fs] & 0xffffffff00000000ULL) | pair.a;
                initial.m_fpr[regs.ft] = (initial.m_fpr[regs.ft] & 0xffffffff00000000ULL) | pair.b;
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
                const auto retired = ee_reference::retire_cop1_candidate(reference, word, true);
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
                    reference.fcr31 != ee_reference::specified_fpu_flags(initial.m_fcsr | pair.product_sticky, 0xc000u, pair.reference_cause))
                {
                    std::fprintf(stderr, "COP1 MAC reference ledger mismatch word=%08x a=%08x b=%08x actual=%08x expected=%08x\n",
                        static_cast<unsigned>(word), static_cast<unsigned>(pair.a), static_cast<unsigned>(pair.b),
                        static_cast<unsigned>(reference_bits), static_cast<unsigned>(pair.reference_bits));
                    return false;
                }
                // Preserve reference and production result/cause policies independently.
                expected.m_fpr[regs.fd] = pair.production_bits;
                expected.m_fcsr = (initial.m_fcsr & ~0xc000u) | pair.production_cause |
                    (pair.production_cause >> 11u) | pair.product_sticky;
                if ((expected.m_fcsr & ~0x0000c018u) != (initial.m_fcsr & ~0x0000c018u) ||
                    (expected.m_fcsr & initial.m_fcsr & 0x18u) != (initial.m_fcsr & 0x18u))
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
                    std::fprintf(stderr, "COP1 mac mismatch word=%08x a=%08x b=%08x actual=%08x reference=%08x expected_production=%08x actual_fcsr=%08x expected_fcsr=%08x\n",
                        static_cast<unsigned>(word), static_cast<unsigned>(pair.a), static_cast<unsigned>(pair.b),
                        static_cast<unsigned>(cpu.m_fpr[regs.fd]), static_cast<unsigned>(reference_bits),
                        static_cast<unsigned>(expected.m_fpr[regs.fd]), static_cast<unsigned>(cpu.m_fcsr),
                        static_cast<unsigned>(expected.m_fcsr));
                    return false;
                }
                ++native_cases;
#endif
                const auto category = (pair.reference_bits != pair.production_bits ? 1u : 0u) |
                    (pair.reference_cause != pair.production_cause ? 2u : 0u);
                ++cases[operation][category];
                if (pair.product_sticky != 0u && pair.production_cause == 0u)
                {
                    ++product_sticky_only;
                }
            }
        }
        return true;
    });
    std::printf("cop1_mac words=%zu madd_match=%zu madd_precision=%zu madd_flags=%zu madd_combined=%zu msub_match=%zu msub_precision=%zu msub_flags=%zu msub_combined=%zu product_sticky_only=%zu callback_refusals=%zu controls=%zu inconsistent_latch_controls=%zu native=%zu\n",
        words, cases[0][0], cases[0][1], cases[0][2], cases[0][3],
        cases[1][0], cases[1][1], cases[1][2], cases[1][3],
        product_sticky_only, refusals, controls, controls_invalid, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 1704u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return ok && words == 12u && controls == 12u && controls_invalid == 12u &&
        refusals == 1704u && product_sticky_only == 128u &&
        cases[0][0] == 708u && cases[0][1] == 144u && cases[0][2] == 0u && cases[0][3] == 0u &&
        cases[1][0] == 684u && cases[1][1] == 168u && cases[1][2] == 0u && cases[1][3] == 0u &&
        native_cases == expected_native;
}
}
