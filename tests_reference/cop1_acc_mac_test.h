#pragma once

#include "cop1_acc_mac_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_acc_mac(ee::ee_memory& memory)
{
    using local_status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 4> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    std::uint64_t seed = 0x95f31ba6c74802edULL;
    std::size_t words = 0u, refusals = 0u, controls = 0u, native_cases = 0u;
    std::size_t cases[2][2][4]{}, controls_invalid = 0u, alias_controls = 0u;
    std::size_t latch_transitions[2][2]{}, product_sticky_only[2]{}, finite_max_without_overflow[2]{};
    const bool ok = cop1_acc_mac_corpus::visit([&](unsigned operation, const auto& regs, std::uint32_t word)
    {
        const bool alias = regs.fd != 0u;
        const auto canonical_word = word & ~0x000007c0u;
        constexpr unsigned probe_fd = 30u;
        const auto fpr_word = (canonical_word & ~0x3fu) | (probe_fd << 6u) | (0x1cu + operation);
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
        const auto rejected = ee_reference::retire_cop1_candidate(disabled, canonical_word, true);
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
                if (alias)
                {
                    const auto alias_result = ee_reference::retire_cop1_candidate(reference, word, true);
                    if (alias_result.status != local_status::invalid_fields || alias_result.gpr ||
                        alias_result.branch || reference != prior)
                    {
                        return false;
                    }
                    ++alias_controls;
                }
                const auto retired = ee_reference::retire_cop1_candidate(reference, canonical_word, true);
                auto probe = prior;
                const auto probe_retired = ee_reference::retire_cop1_candidate(probe, fpr_word, true);
                if (retired.status != local_status::completed || retired.gpr || retired.branch ||
                    reference.fpr != prior.fpr || reference.revision != prior.revision ||
                    reference.acc_overflow != ((reference.fcr31 & 0x8000u) != 0u) ||
                    probe_retired.status != local_status::completed || probe_retired.gpr ||
                    probe_retired.branch || probe.acc != prior.acc || probe.acc_overflow != prior.acc_overflow ||
                    probe.revision != prior.revision || probe.fpr[probe_fd] != reference.acc ||
                    probe.fcr31 != reference.fcr31)
                {
                    return false;
                }
                for (unsigned reg = 0u; reg < 32u; ++reg)
                {
                    if (reg != probe_fd && probe.fpr[reg] != prior.fpr[reg])
                    {
                        return false;
                    }
                }
                const auto reference_bits = reference.acc;
                auto expected = initial;
                if (reference_bits != pair.reference_bits ||
                    reference.fcr31 != ee_reference::specified_fpu_flags(initial.m_fcsr | pair.product_sticky, 0xc000u, pair.reference_cause))
                {
                    std::fprintf(stderr, "COP1 ACC MAC reference ledger mismatch word=%08x a=%08x b=%08x actual=%08x expected=%08x\n",
                        static_cast<unsigned>(word), static_cast<unsigned>(pair.a), static_cast<unsigned>(pair.b),
                        static_cast<unsigned>(reference_bits), static_cast<unsigned>(pair.reference_bits));
                    return false;
                }
                // Preserve reference and production result/cause policies independently.
                expected.m_fpu_acc = pair.production_bits;
                expected.m_fpu_acc_overflow = (pair.production_cause & 0x8000u) != 0u ? 1u : 0u;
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
                    std::fprintf(stderr, "COP1 acc mac mismatch word=%08x a=%08x b=%08x prior_acc=%08x prior_latch=%u actual_acc=%08x reference_acc=%08x expected_acc=%08x actual_latch=%u expected_latch=%u actual_fcsr=%08x expected_fcsr=%08x\n",
                        static_cast<unsigned>(word), static_cast<unsigned>(pair.a), static_cast<unsigned>(pair.b),
                        static_cast<unsigned>(pair.acc), static_cast<unsigned>(pair.latch),
                        static_cast<unsigned>(cpu.m_fpu_acc), static_cast<unsigned>(reference_bits),
                        static_cast<unsigned>(expected.m_fpu_acc), static_cast<unsigned>(cpu.m_fpu_acc_overflow),
                        static_cast<unsigned>(expected.m_fpu_acc_overflow), static_cast<unsigned>(cpu.m_fcsr),
                        static_cast<unsigned>(expected.m_fcsr));
                    return false;
                }
                ++native_cases;
#endif
                const auto category = (pair.reference_bits != pair.production_bits ? 1u : 0u) |
                    (pair.reference_cause != pair.production_cause ? 2u : 0u);
                const unsigned scope = alias ? 1u : 0u;
                ++cases[operation][scope][category];
                ++latch_transitions[pair.latch][expected.m_fpu_acc_overflow];
                if (pair.product_sticky != 0u && pair.production_cause == 0u)
                {
                    ++product_sticky_only[scope];
                }
                if ((expected.m_fpu_acc & 0x7fffffffu) == 0x7fffffffu &&
                    expected.m_fpu_acc_overflow == 0u)
                {
                    ++finite_max_without_overflow[scope];
                }
            }
        }
        return true;
    });
    std::printf("cop1_acc_mac words=%zu madda_match=%zu madda_precision=%zu madda_flags=%zu madda_combined=%zu madda_alias_match=%zu madda_alias_precision=%zu madda_alias_flags=%zu madda_alias_combined=%zu msuba_match=%zu msuba_precision=%zu msuba_flags=%zu msuba_combined=%zu msuba_alias_match=%zu msuba_alias_precision=%zu msuba_alias_flags=%zu msuba_alias_combined=%zu latch00=%zu latch01=%zu latch10=%zu latch11=%zu sticky_only=%zu alias_sticky_only=%zu finite_max_no_overflow=%zu alias_finite_max_no_overflow=%zu callback_refusals=%zu controls=%zu inconsistent_latch_controls=%zu alias_controls=%zu native=%zu\n",
        words, cases[0][0][0], cases[0][0][1], cases[0][0][2], cases[0][0][3],
        cases[0][1][0], cases[0][1][1], cases[0][1][2], cases[0][1][3],
        cases[1][0][0], cases[1][0][1], cases[1][0][2], cases[1][0][3],
        cases[1][1][0], cases[1][1][1], cases[1][1][2], cases[1][1][3],
        latch_transitions[0][0], latch_transitions[0][1], latch_transitions[1][0], latch_transitions[1][1],
        product_sticky_only[0], product_sticky_only[1], finite_max_without_overflow[0],
        finite_max_without_overflow[1], refusals, controls, controls_invalid, alias_controls, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 1488u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return ok && words == 12u && controls == 12u && controls_invalid == 12u &&
        refusals == 1488u && alias_controls == 320u &&
        cases[0][0][0] == 492u && cases[0][0][1] == 92u && cases[0][0][2] == 0u && cases[0][0][3] == 0u &&
        cases[0][1][0] == 132u && cases[0][1][1] == 28u && cases[0][1][2] == 0u && cases[0][1][3] == 0u &&
        cases[1][0][0] == 472u && cases[1][0][1] == 112u && cases[1][0][2] == 0u && cases[1][0][3] == 0u &&
        cases[1][1][0] == 128u && cases[1][1][1] == 32u && cases[1][1][2] == 0u && cases[1][1][3] == 0u &&
        latch_transitions[0][0] == 1072u && latch_transitions[0][1] == 128u &&
        latch_transitions[1][0] == 0u && latch_transitions[1][1] == 288u &&
        product_sticky_only[0] == 88u && product_sticky_only[1] == 24u &&
        finite_max_without_overflow[0] == 80u && finite_max_without_overflow[1] == 16u &&
        native_cases == expected_native;
}
}
