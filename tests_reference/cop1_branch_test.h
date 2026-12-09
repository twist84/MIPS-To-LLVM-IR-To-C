#pragma once

#include "cop1_branch_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_branches()
{
    namespace corpus = cop1_branch_corpus;
    using status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 4> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    constexpr std::array<std::uint32_t, 4> pcs{0x00100000u, 0x7ffffffcu, 0xfffffffcu, 0u};
    constexpr std::array<std::uint16_t, 8> offsets{0u, 1u, 2u, 4u, 0x7fffu, 0x8000u, 0xfffcu, 0xffffu};
    std::size_t boundaries = 0u, controls = 0u;
    for (const auto pc : pcs)
    {
        for (const auto offset : offsets)
        {
            for (unsigned selector = 0u; selector < 4u; ++selector)
            {
                const auto word = corpus::branch_word(selector, offset);
                const auto decoded = ee::decode(pc, word);
                const auto delta = (static_cast<std::uint32_t>(offset) |
                    ((offset & 0x8000u) != 0u ? 0xffff0000u : 0u)) << 2u;
                const auto target = pc + 4u + delta;
                if (decoded.valid != ee::e_ee_valid::VALID || !decoded.has_delay_slot ||
                    decoded.branch_likely != ((selector & 2u) != 0u) ||
                    static_cast<std::uint32_t>(decoded.branch_target) != target)
                {
                    return false;
                }
                for (const auto flags : flag_words)
                {
                    ee_reference::s_cop1_local_state state{};
                    state.fcr31 = flags;
                    const auto before = state;
                    const bool taken = ((flags & 0x800000u) != 0u) == ((selector & 1u) != 0u);
                    const auto result = ee_reference::retire_cop1_candidate(state, word, true, {}, pc);
                    if (result.status != status::branch_boundary || result.gpr || !result.branch ||
                        result.branch->taken != taken ||
                        result.branch->execute_delay != (taken || (selector & 2u) == 0u) ||
                        result.branch->successor != (taken ? target : pc + 8u) || state != before)
                    {
                        return false;
                    }
                    ++boundaries;
                }
            }
        }
    }
    for (unsigned selector = 0u; selector < 32u; ++selector)
    {
        ee_reference::s_cop1_local_state state{};
        const auto before = state;
        const auto word = corpus::branch_word(selector, 4u);
        if (selector >= 4u)
        {
            if (ee::decode(entry_pc, word).valid != ee::e_ee_valid::INVALID ||
                ee_reference::retire_cop1_candidate(state, word, true, {}, entry_pc).status != status::invalid_fields ||
                state != before)
            {
                return false;
            }
            ++controls;
        }
        else
        {
            if (ee_reference::retire_cop1_candidate(state, word, false, {}, entry_pc).status != status::unusable ||
                ee_reference::retire_cop1_candidate(state, word, true, {}, entry_pc + 1u).status != status::invalid_fields ||
                ee_reference::retire_cop1_candidate(state, word, true, {}, entry_pc, true).status != status::invalid_fields ||
                state != before)
            {
                return false;
            }
            controls += 3u;
        }
    }
    std::uint64_t seed = 0x3f1a8b76e9c042d5ULL;
    std::size_t fixtures = 0u, cases = 0u, native_cases = 0u, taken_cases = 0u;
    std::size_t executed_slots = 0u, annulled_slots = 0u, flipped_conditions = 0u;
    const bool ok = corpus::visit([&](unsigned index, const corpus::s_fixture& fixture)
    {
        ++fixtures;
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
            reference.fcr31 = flags;
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
                initial.m_fpr[reg] = next_value(seed);
            }
            initial.m_gpr[0] = {};
            initial.m_fpr[1] = (initial.m_fpr[1] & 0xffffffff00000000ULL) | 0x3f800000u;
            initial.m_fpr[3] = 0xabcdef01deadbeefULL;
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                reference.fpr[reg] = static_cast<std::uint32_t>(initial.m_fpr[reg]);
            }
            const bool condition = fixture.prelude == 0u ? (flags & 0x800000u) != 0u : fixture.prelude == 2u;
            // CTC1 changes the condition to its opposite after the branch
            // has sampled it. Preserve all other architecturally writable flags.
            const auto slot_flags = (flags & ~0x800000u) | (condition ? 0u : 0x800000u);
            initial.m_gpr[11].m_lo = 0xdeadbeef00000000ULL | slot_flags;
            auto expected = initial;
            std::uint32_t branch_pc = entry_pc;
            if (fixture.prelude != 0u)
            {
                const auto pre = ee_reference::retire_cop1_candidate(reference, corpus::prelude_word(fixture.prelude), true);
                if (pre.status != status::completed || pre.gpr || pre.branch)
                {
                    return false;
                }
                expected.m_fcsr = (flags & ~0x800000u) | (condition ? 0x800000u : 0u);
                branch_pc += 4u;
            }
            const auto before_branch = reference;
            const bool taken = condition == ((fixture.selector & 1u) != 0u);
            const bool execute_slot = taken || (fixture.selector & 2u) == 0u;
            const auto successor = taken ? branch_pc + (fixture.offset == 4u ? 20u : 0xfffffff4u) : branch_pc + 8u;
            const auto branch = ee_reference::retire_cop1_candidate(reference,
                corpus::branch_word(fixture.selector, fixture.offset), true, {}, branch_pc);
            if (branch.status != status::branch_boundary || branch.gpr || !branch.branch ||
                branch.branch->taken != taken || branch.branch->execute_delay != execute_slot ||
                branch.branch->successor != successor || reference != before_branch ||
                reference.fcr31 != expected.m_fcsr)
            {
                return false;
            }
            if (execute_slot)
            {
                const auto delay = ee_reference::retire_cop1_candidate(reference, corpus::slot_word(fixture.slot),
                    true, initial.m_gpr[11].m_lo, branch_pc + 4u, true);
                if (delay.status != status::completed || delay.gpr || delay.branch)
                {
                    return false;
                }
                if (fixture.slot == 0u)
                {
                    expected.m_fpr[3] = 0x3f800000u;
                }
                else
                {
                    expected.m_fcsr = slot_flags;
                    ++flipped_conditions;
                }
                ++executed_slots;
            }
            else
            {
                ++annulled_slots;
            }
            if (reference.fcr31 != expected.m_fcsr || reference.acc != initial.m_fpu_acc ||
                reference.acc_overflow != true || reference.revision != 0x30u)
            {
                return false;
            }
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                if (reference.fpr[reg] != static_cast<std::uint32_t>(expected.m_fpr[reg]))
                {
                    return false;
                }
            }
            ++cases;
            if (taken)
            {
                ++taken_cases;
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            auto cpu = initial;
            const auto function = scalar_native::find_cop1_branch(index);
            constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
            if (function == nullptr || function(&cpu, nullptr) != dispatch ||
                cpu.m_pc != successor || cpu.m_exit_reason != dispatch ||
                !same_cop1_storage(cpu, expected))
            {
                std::fprintf(stderr, "COP1 branch mismatch fixture=%u flags=%08x pc=%08x expected_pc=%08x fcsr=%08x expected_fcsr=%08x\n",
                    index, static_cast<unsigned>(flags), static_cast<unsigned>(cpu.m_pc),
                    static_cast<unsigned>(successor), static_cast<unsigned>(cpu.m_fcsr),
                    static_cast<unsigned>(expected.m_fcsr));
                return false;
            }
            ++native_cases;
#else
            static_cast<void>(index);
#endif
        }
        return true;
    });
    std::printf("cop1_branch boundaries=%zu controls=%zu fixtures=%zu cases=%zu taken=%zu not_taken=%zu slots=%zu annulled=%zu flipped=%zu native=%zu\n",
        boundaries, controls, fixtures, cases, taken_cases, cases - taken_cases, executed_slots,
        annulled_slots, flipped_conditions, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 192u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return ok && boundaries == 512u && controls == 40u && fixtures == 48u &&
        cases == 192u && taken_cases == 96u && executed_slots == 144u &&
        annulled_slots == 48u && flipped_conditions == 72u && native_cases == expected_native;
}
}
