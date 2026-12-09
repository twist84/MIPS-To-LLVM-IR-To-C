#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
// Selected raw arithmetic observations from unknownbrackets/ps2autotests
// 97469ffbed8631277b94e28d01dabd702aa97ef3, arithmetic.expected
// blob 60739a74b0730336fca22045fe267498a5770198.
// ADD/ADDA and SUB/SUBA have identical recorded destination words.
// Causes are synthetic projections of the pinned arithmetic policies.
bool compare_cop1_historical_arithmetic(ee::ee_memory& memory)
{
    using status = ee_reference::e_cop1_local_status;
    struct s_unary
    {
        std::uint32_t a, abs, mov, neg;
    };
    struct s_binary
    {
        std::uint32_t a, b, add, sub, min, max, add_cause, sub_cause;
    };
    constexpr std::array<s_unary, 9> unary_rows{{
        {0x00000000u, 0x00000000u, 0x00000000u, 0x80000000u},
        {0x80000000u, 0x00000000u, 0x80000000u, 0x00000000u},
        {0x3f800000u, 0x3f800000u, 0x3f800000u, 0xbf800000u},
        {0x40000000u, 0x40000000u, 0x40000000u, 0xc0000000u},
        {0x40400000u, 0x40400000u, 0x40400000u, 0xc0400000u},
        {0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu},
        {0xffffffffu, 0x7fffffffu, 0xffffffffu, 0x7fffffffu},
        {0x7f800000u, 0x7f800000u, 0x7f800000u, 0xff800000u},
        {0xff800000u, 0x7f800000u, 0xff800000u, 0x7f800000u},
    }};
    constexpr std::array<s_binary, 19> binary_rows{{
        {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x80000000u, 0x00000000u, 0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x3f800000u, 0x3f800000u, 0xbf800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x3f800000u, 0x3f800000u, 0x40000000u, 0x00000000u, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x3f800000u, 0x00000000u, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x40000000u, 0x40000000u, 0x40800000u, 0x00000000u, 0x40000000u, 0x40000000u, 0x00000000u, 0x00000000u},
        {0x40400000u, 0x3f800000u, 0x40800000u, 0x40000000u, 0x3f800000u, 0x40400000u, 0x00000000u, 0x00000000u},
        {0x40400000u, 0x40400000u, 0x40c00000u, 0x00000000u, 0x40400000u, 0x40400000u, 0x00000000u, 0x00000000u},
        {0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x00000000u, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x7fffffffu, 0xffffffffu, 0x00000000u, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0x00000000u, 0x00008000u},
        {0xffffffffu, 0x7fffffffu, 0x00000000u, 0xffffffffu, 0xffffffffu, 0x7fffffffu, 0x00000000u, 0x00008000u},
        {0xffffffffu, 0xffffffffu, 0xffffffffu, 0x00000000u, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x7fffffffu, 0x00000000u, 0x7fffffffu, 0x7fffffffu, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7f800000u, 0x7f800000u, 0xff800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x00000000u},
        {0x7f800000u, 0x7f800000u, 0x7fffffffu, 0x00000000u, 0x7f800000u, 0x7f800000u, 0x00008000u, 0x00000000u},
        {0xff800000u, 0x7f800000u, 0x00000000u, 0xffffffffu, 0xff800000u, 0x7f800000u, 0x00000000u, 0x00008000u},
    }};
    constexpr std::array<std::uint32_t, 4> flags{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    std::uint64_t seed = 0x81fcb35a2d6974e0ULL;
    std::size_t observations = 0u;
    std::size_t refusals = 0u, native_cases = 0u;
    const auto check = [&](std::uint32_t word, std::uint32_t a, std::uint32_t b,
        std::uint32_t result, std::uint32_t cause, unsigned fd,
        bool accumulator, bool unary, bool preserve_flags)
    {
        if (ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID)
        {
            return false;
        }
        for (const auto prior_flags : flags)
        {
            ee::s_ee_cpu_state initial{};
            initial.m_pc = entry_pc;
            initial.m_cop0[12] = 0x20000000u;
            initial.m_cop0[4] = 0x12345670u;
            initial.m_cop0[14] = 0x00123400u;
            initial.m_fcsr = prior_flags;
            initial.m_fpu_acc = 0x7fffffffu;
            initial.m_fpu_acc_overflow = 1u;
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
            initial.m_fpr[1] = (initial.m_fpr[1] & 0xffffffff00000000ULL) | a;
            if (!unary)
            {
                initial.m_fpr[2] = (initial.m_fpr[2] & 0xffffffff00000000ULL) | b;
            }
            ee_reference::s_cop1_local_state reference{};
            reference.revision = 0x30u;
            reference.acc = initial.m_fpu_acc;
            reference.acc_overflow = true;
            reference.fcr31 = prior_flags;
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                reference.fpr[reg] = static_cast<std::uint32_t>(initial.m_fpr[reg]);
            }
            auto expected_reference = reference;
            auto expected = initial;
            // Historical transcript observes only the destination word.
            // FCSR/latch are independently derived scoped state controls.
            expected.m_fcsr = preserve_flags ? prior_flags :
                (prior_flags & ~0xc000u) | cause | (cause >> 11u);
            expected_reference.fcr31 = expected.m_fcsr;
            if (accumulator)
            {
                expected.m_fpu_acc = result;
                expected.m_fpu_acc_overflow = (cause & 0x8000u) != 0u ? 1u : 0u;
                expected_reference.acc = result;
                expected_reference.acc_overflow = expected.m_fpu_acc_overflow != 0u;
            }
            else
            {
                expected.m_fpr[fd] = result;
                expected_reference.fpr[fd] = result;
            }
            const auto retired = ee_reference::retire_cop1_candidate(reference, word, true);
            if (retired.status != status::completed || retired.gpr || retired.branch ||
                reference != expected_reference)
            {
                std::fprintf(stderr, "Historical COP1 arithmetic reference mismatch word=%08x a=%08x b=%08x result=%08x\n",
                    static_cast<unsigned>(word), static_cast<unsigned>(a),
                    static_cast<unsigned>(b), static_cast<unsigned>(result));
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
                std::fprintf(stderr, "Historical COP1 arithmetic native mismatch word=%08x a=%08x b=%08x result=%08x\n",
                    static_cast<unsigned>(word), static_cast<unsigned>(a),
                    static_cast<unsigned>(b), static_cast<unsigned>(result));
                return false;
            }
            ++native_cases;
#else
            // The reference-only harness still checks expected architectural
            // words above and the actual callback refusal.
            static_cast<void>(expected);
#endif
        }
        return true;
    };

    for (const auto& row : unary_rows)
    {
        if (!check(0x46000885u, row.a, 0u, row.abs, 0u, 2u, false, true, false) ||
            !check(0x46000886u, row.a, 0u, row.mov, 0u, 2u, false, true, true) ||
            !check(0x46000887u, row.a, 0u, row.neg, 0u, 2u, false, true, false))
        {
            return false;
        }
        observations += 3u;
    }
    for (const auto& row : binary_rows)
    {
        if (!check(0x460208c0u, row.a, row.b, row.add, row.add_cause, 3u, false, false, false) ||
            !check(0x460208c1u, row.a, row.b, row.sub, row.sub_cause, 3u, false, false, false) ||
            !check(0x460208e8u, row.a, row.b, row.max, 0u, 3u, false, false, false) ||
            !check(0x460208e9u, row.a, row.b, row.min, 0u, 3u, false, false, false) ||
            !check(0x46020818u, row.a, row.b, row.add, row.add_cause, 0u, true, false, false) ||
            !check(0x46020819u, row.a, row.b, row.sub, row.sub_cause, 0u, true, false, false))
        {
            return false;
        }
        observations += 6u;
    }
    std::printf("cop1_historical_arithmetic observations=%zu callback_refusals=%zu native=%zu new_native_fixtures=0\n",
        observations, refusals, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 564u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return observations == 141u && refusals == 564u && native_cases == expected_native;
}
}
