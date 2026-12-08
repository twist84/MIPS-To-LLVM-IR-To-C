#pragma once

#include "cop1_acc_primitive_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_acc_primitives(ee::ee_memory& memory)
{
    using local_status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 4> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    std::uint64_t seed = 0x7d6e9b0ac135f824ULL;
    std::size_t words = 0u, controls = 0u, refusals = 0u, native_cases = 0u;
    std::size_t cases[3][2][2]{};
    std::size_t latch_transitions[2][2]{};
    std::size_t finite_max_without_overflow = 0u;
    const bool ok = cop1_acc_primitive_corpus::visit([&](unsigned operation,
        const auto& regs, std::uint32_t word)
    {
        const bool alias = regs.fd != 0u;
        const auto canonical_word = word & ~0x000007c0u;
        // Independent FPR destination for a reference-only metamorphic
        // comparison, deliberately distinct from either source register.
        constexpr unsigned probe_fd = 30u;
        const auto fpr_word = (canonical_word & ~0x3fu) | (probe_fd << 6u) | operation;
        if (ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID)
        {
            return false;
        }
        ++words;
        ee_reference::s_cop1_local_state disabled{};
        const auto disabled_before = disabled;
        const auto unavailable = ee_reference::retire_cop1_candidate(disabled, word, false);
        if (unavailable.status != local_status::unusable || unavailable.gpr ||
            unavailable.branch || disabled != disabled_before)
        {
            return false;
        }
        ++controls;
        return cop1_acc_primitive_corpus::visit_operands(operation, [&](const auto& pair)
        {
            if (regs.fs == regs.ft && pair.a != pair.b)
            {
                return true;
            }
            for (const auto flags : flag_words)
            {
                for (const auto acc : cop1_acc_primitive_corpus::initial_acc)
                {
                    for (unsigned latch = 0u; latch < 2u; ++latch)
                    {
                        ee::s_ee_cpu_state initial{};
                        initial.m_pc = entry_pc;
                        initial.m_cop0[12] = 0x20000000u;
                        initial.m_cop0[4] = 0x12345670u;
                        initial.m_cop0[14] = 0x00123400u;
                        initial.m_fcsr = flags;
                        initial.m_fpu_acc = acc;
                        initial.m_fpu_acc_overflow = latch;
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
                        reference.acc = acc;
                        reference.acc_overflow = latch != 0u;
                        reference.fcr31 = flags;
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
                        auto probe = prior;
                        const auto probe_retired = ee_reference::retire_cop1_candidate(probe, fpr_word, true);
                        if (retired.status != local_status::completed || retired.gpr || retired.branch ||
                            probe_retired.status != local_status::completed || probe_retired.gpr ||
                            probe_retired.branch || probe.acc != prior.acc ||
                            probe.acc_overflow != prior.acc_overflow || reference.fpr != prior.fpr ||
                            reference.revision != prior.revision || probe.revision != prior.revision ||
                            reference.acc != probe.fpr[probe_fd] || reference.fcr31 != probe.fcr31 ||
                            reference.acc_overflow != ((reference.fcr31 & 0x8000u) != 0u))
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
                        if (pair.exact && (reference.acc != pair.reference_bits ||
                            reference.fcr31 != ee_reference::specified_fpu_flags(flags, 0xc000u, pair.cause)))
                        {
                            std::fprintf(stderr, "COP1 ACC primitive reference mismatch word=%08x a=%08x b=%08x\n",
                                static_cast<unsigned>(word), static_cast<unsigned>(pair.a), static_cast<unsigned>(pair.b));
                            return false;
                        }
                        auto expected = initial;
                        expected.m_fpu_acc = pair.exact ? pair.production_bits : reference.acc;
                        expected.m_fcsr = reference.fcr31;
                        expected.m_fpu_acc_overflow = (reference.fcr31 & 0x8000u) != 0u ? 1u : 0u;
                        if ((expected.m_fcsr & ~0xc018u) != (flags & ~0xc018u) ||
                            (expected.m_fcsr & flags & 0x18u) != (flags & 0x18u))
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
                            std::fprintf(stderr, "COP1 ACC primitive mismatch word=%08x a=%08x b=%08x prior_acc=%08x prior_latch=%u actual_acc=%08x expected_acc=%08x actual_latch=%u expected_latch=%u actual_flags=%08x expected_flags=%08x\n",
                                static_cast<unsigned>(word), static_cast<unsigned>(pair.a), static_cast<unsigned>(pair.b),
                                static_cast<unsigned>(acc), latch, static_cast<unsigned>(cpu.m_fpu_acc),
                                static_cast<unsigned>(expected.m_fpu_acc), static_cast<unsigned>(cpu.m_fpu_acc_overflow),
                                static_cast<unsigned>(expected.m_fpu_acc_overflow), static_cast<unsigned>(cpu.m_fcsr),
                                static_cast<unsigned>(expected.m_fcsr));
                            return false;
                        }
                        ++native_cases;
#endif
                        ++cases[operation][alias ? 1u : 0u][expected.m_fpu_acc != reference.acc ? 1u : 0u];
                        ++latch_transitions[latch][expected.m_fpu_acc_overflow];
                        if ((expected.m_fpu_acc & 0x7fffffffu) == 0x7fffffffu &&
                            expected.m_fpu_acc_overflow == 0u)
                        {
                            ++finite_max_without_overflow;
                        }
                    }
                }
            }
            return true;
        });
    });
    std::printf("cop1_acc_primitive words=%zu adda_match=%zu adda_difference=%zu adda_alias_match=%zu adda_alias_difference=%zu suba_match=%zu suba_difference=%zu suba_alias_match=%zu suba_alias_difference=%zu mula_match=%zu mula_difference=%zu mula_alias_match=%zu mula_alias_difference=%zu latch00=%zu latch01=%zu latch10=%zu latch11=%zu finite_max_no_overflow=%zu callback_refusals=%zu controls=%zu native=%zu\n",
        words, cases[0][0][0], cases[0][0][1], cases[0][1][0], cases[0][1][1],
        cases[1][0][0], cases[1][0][1], cases[1][1][0], cases[1][1][1],
        cases[2][0][0], cases[2][0][1], cases[2][1][0], cases[2][1][1],
        latch_transitions[0][0], latch_transitions[0][1], latch_transitions[1][0],
        latch_transitions[1][1], finite_max_without_overflow, refusals, controls, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 14832u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return ok && words == 18u && controls == 18u && refusals == 14832u &&
        cases[0][0][0] == 3024u && cases[0][0][1] == 576u &&
        cases[0][1][0] == 912u && cases[0][1][1] == 192u &&
        cases[1][0][0] == 2520u && cases[1][0][1] == 1080u &&
        cases[1][1][0] == 744u && cases[1][1][1] == 360u &&
        cases[2][0][0] == 3720u && cases[2][0][1] == 432u &&
        cases[2][1][0] == 1128u && cases[2][1][1] == 144u &&
        latch_transitions[0][0] != 0u && latch_transitions[0][1] != 0u &&
        latch_transitions[0][0] == latch_transitions[1][0] &&
        latch_transitions[0][1] == latch_transitions[1][1] &&
        latch_transitions[0][0] + latch_transitions[0][1] == 7416u &&
        finite_max_without_overflow != 0u && native_cases == expected_native;
}
}
