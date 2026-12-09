#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
// Selected raw observations from unknownbrackets/ps2autotests
// 97469ffbed8631277b94e28d01dabd702aa97ef3.
// compare.expected blob 2fe6dcb3c2e92012a4e07522e4863a51184e837f;
// convert.expected blob 1bbd5484438321d775f92cbe8a1d9341c668d7ba.
// Historical comparison observes FCC0 only, conversion observes FD only.
// All remaining state expectations are scoped synthetic controls.
bool compare_cop1_historical_compare_convert(ee::ee_memory& memory)
{
    using status = ee_reference::e_cop1_local_status;
    struct s_comparison
    {
        std::uint32_t a, b, condition_mask;
    };
    struct s_conversion
    {
        std::uint32_t value, ws, sw;
    };
    // Mask order is C.F, C.EQ, C.LT, C.LE.
    constexpr std::array<s_comparison, 23> comparisons{{
        {0x00000000u, 0x00000000u, 10u},
        {0x00000000u, 0x80000000u, 10u},
        {0x80000000u, 0x00000000u, 10u},
        {0x80000000u, 0x80000000u, 10u},
        {0x00000000u, 0x3f800000u, 12u},
        {0x3f800000u, 0x3f800000u, 10u},
        {0x3f800000u, 0x00000000u, 0u},
        {0x40000000u, 0x40000000u, 10u},
        {0x40400000u, 0x3f800000u, 0u},
        {0x40400000u, 0x40400000u, 10u},
        {0x7fffffffu, 0x7fffffffu, 10u},
        {0x7fffffffu, 0xffffffffu, 0u},
        {0xffffffffu, 0x7fffffffu, 12u},
        {0xffffffffu, 0xffffffffu, 10u},
        {0x7fffffffu, 0x00000000u, 0u},
        {0x00000000u, 0x00000001u, 10u},
        {0x00000001u, 0x00000000u, 10u},
        {0x00000000u, 0x7fffffffu, 12u},
        {0x00000000u, 0x7f800000u, 12u},
        {0x7f800000u, 0x7f800000u, 10u},
        {0x7f800000u, 0x7f800001u, 12u},
        {0x7f800001u, 0x7f800000u, 0u},
        {0xff800000u, 0x7f800000u, 12u},
    }};
    constexpr std::array<s_conversion, 21> conversions{{
        {0x00000000u, 0x00000000u, 0x00000000u},
        {0x80000000u, 0x00000000u, 0xcf000000u},
        {0x3f800000u, 0x00000001u, 0x4e7e0000u},
        {0x40000000u, 0x00000002u, 0x4e800000u},
        {0x40400000u, 0x00000003u, 0x4e808000u},
        {0x7fffffffu, 0x7fffffffu, 0x4effffffu},
        {0xffffffffu, 0x80000000u, 0xbf800000u},
        {0x7f800000u, 0x7fffffffu, 0x4eff0000u},
        {0xff800000u, 0x80000000u, 0xcb000000u},
        {0x00000005u, 0x00000000u, 0x40a00000u},
        {0x0000ffffu, 0x00000000u, 0x477fff00u},
        {0x4f000000u, 0x7fffffffu, 0x4e9e0000u},
        {0xcf000000u, 0x80000000u, 0xce440000u},
        {0x4effffffu, 0x7fffff80u, 0x4e9dffffu},
        {0xceffffffu, 0x80000080u, 0xce440000u},
        {0x3fbeb852u, 0x00000001u, 0x4e7efae1u},
        {0x3fc00000u, 0x00000001u, 0x4e7f0000u},
        {0x3fc147aeu, 0x00000001u, 0x4e7f051eu},
        {0xbfbeb852u, 0xffffffffu, 0xce80828fu},
        {0xbfc00000u, 0xffffffffu, 0xce808000u},
        {0xbfc147aeu, 0xffffffffu, 0xce807d70u},
    }};
    constexpr std::array<std::uint32_t, 4> compare_words{
        0x46020830u, 0x46020832u, 0x46020834u, 0x46020836u
    };
    constexpr std::array<std::uint32_t, 4> flags{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    std::uint64_t seed = 0x2af406ced95b3781ULL;
    std::size_t comparisons_checked = 0u, conversions_checked = 0u;
    std::size_t refusals = 0u, native_cases = 0u;
    const auto check = [&](std::uint32_t word, std::uint32_t a, std::uint32_t b,
        std::uint32_t result, bool comparison)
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
            if (comparison)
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
            if (comparison)
            {
                expected.m_fcsr = (prior_flags & ~0x00800000u) |
                    (result != 0u ? 0x00800000u : 0u);
                expected_reference.fcr31 = expected.m_fcsr;
            }
            else
            {
                expected.m_fpr[2] = result;
                expected_reference.fpr[2] = result;
            }
            const auto retired = ee_reference::retire_cop1_candidate(reference, word, true);
            if (retired.status != status::completed || retired.gpr || retired.branch ||
                reference != expected_reference)
            {
                std::fprintf(stderr, "Historical COP1 reference mismatch word=%08x a=%08x b=%08x result=%08x\n",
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
                std::fprintf(stderr, "Historical COP1 native mismatch word=%08x a=%08x b=%08x result=%08x\n",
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
    for (const auto& row : comparisons)
    {
        for (unsigned op = 0u; op < compare_words.size(); ++op)
        {
            if (!check(compare_words[op], row.a, row.b, (row.condition_mask >> op) & 1u, true))
            {
                return false;
            }
            ++comparisons_checked;
        }
    }
    for (const auto& row : conversions)
    {
        if (!check(0x460008a4u, row.value, 0u, row.ws, false) ||
            !check(0x468008a0u, row.value, 0u, row.sw, false))
        {
            return false;
        }
        conversions_checked += 2u;
    }
    std::printf("cop1_historical_compare_convert comparisons=%zu conversions=%zu callback_refusals=%zu native=%zu new_native_fixtures=0\n",
        comparisons_checked, conversions_checked, refusals, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 536u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return comparisons_checked == 92u && conversions_checked == 42u &&
        refusals == 536u && native_cases == expected_native;
}
}
