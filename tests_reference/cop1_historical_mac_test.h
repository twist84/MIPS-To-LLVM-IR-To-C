#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
// Pinned ps2autotests 97469ffbed8631277b94e28d01dabd702aa97ef3,
// muldiv.expected 1b7e23fb49b4f48937e9a563734a5fb471cfc109;
// setup/readback source muldiv.cpp 20ac1c7c8b1a5d5648e67e67d25e65254f2977f9.
// SET_ACC_U32 uses ADDA(raw, -0), projected to the same raw word and
// clear overflow latch for every selected input. PRINT_ACC uses MADD
// (-0, +0). These are source-derived projections, not observed latch
// or FCSR values. Direct ACC assertions also constrain the hidden state
// more tightly than the historical readback alone.
bool compare_cop1_historical_mac(ee::ee_memory& memory)
{
    using status = ee_reference::e_cop1_local_status;
    struct s_observation
    {
        std::uint32_t word, acc, a, b, result, cause, product_sticky;
    };
    constexpr std::array<s_observation, 128> rows{{
        {0x460208dcu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x80000000u, 0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x40000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x40000000u, 0x40000000u, 0x40000000u, 0x40c00000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x40400000u, 0x40400000u, 0x3f800000u, 0x40c00000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x40400000u, 0x40400000u, 0x41100000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0xffffffffu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x7fffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0xffffffffu, 0x7fffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0xffffffffu, 0x7fffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0xffffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0xffffffffu, 0x00000000u, 0x00000000u, 0xffffffffu, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0x7f800000u, 0x7f800000u, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0x7f800000u, 0x7f800000u, 0x7f800000u, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0x00000000u, 0xff800000u, 0x7f800000u, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0xff800000u, 0xff800000u, 0x7f800000u, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208dcu, 0xff800000u, 0x00000000u, 0x00000000u, 0xff800000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x80000000u, 0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x40000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x40000000u, 0x40000000u, 0x40000000u, 0x40c00000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x40400000u, 0x40400000u, 0x3f800000u, 0x40c00000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x40400000u, 0x40400000u, 0x41100000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0xffffffffu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x7fffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0xffffffffu, 0x7fffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0xffffffffu, 0x7fffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0xffffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0xffffffffu, 0x00000000u, 0x00000000u, 0xffffffffu, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0x7f800000u, 0x7f800000u, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0x7f800000u, 0x7f800000u, 0x7f800000u, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0x00000000u, 0xff800000u, 0x7f800000u, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0xff800000u, 0xff800000u, 0x7f800000u, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081eu, 0xff800000u, 0x00000000u, 0x00000000u, 0xff800000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x80000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x3f800000u, 0x3f800000u, 0xbf800000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x40000000u, 0x40000000u, 0x40000000u, 0xc0000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x40400000u, 0x40400000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x40400000u, 0x40400000u, 0xc1100000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0xffffffffu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0xffffffffu, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0xffffffffu, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0xffffffffu, 0x00000000u, 0x00000000u, 0xffffffffu, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0x7f800000u, 0x7f800000u, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0x7f800000u, 0x7f800000u, 0x7f800000u, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0x00000000u, 0xff800000u, 0x7f800000u, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0xff800000u, 0xff800000u, 0x7f800000u, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x460208ddu, 0xff800000u, 0x00000000u, 0x00000000u, 0xff800000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x80000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x3f800000u, 0x3f800000u, 0xbf800000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x3f800000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x40000000u, 0x40000000u, 0x40000000u, 0xc0000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x40400000u, 0x40400000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x40400000u, 0x40400000u, 0xc1100000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0xffffffffu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0x7fffffffu, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0xffffffffu, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0xffffffffu, 0x7fffffffu, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0xffffffffu, 0x00000000u, 0x00000000u, 0xffffffffu, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x00000000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0x7f800000u, 0x7f800000u, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0x7f800000u, 0x7f800000u, 0x7f800000u, 0xffffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0x00000000u, 0xff800000u, 0x7f800000u, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0xff800000u, 0xff800000u, 0x7f800000u, 0x7fffffffu, 0x00008000u, 0x00000000u},
        {0x4602081fu, 0xff800000u, 0x00000000u, 0x00000000u, 0xff800000u, 0x00000000u, 0x00000000u},
    }};
    constexpr std::array<std::uint32_t, 4> flags{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u
    };
    std::uint64_t seed = 0xb81e5fc30d6942a7ULL;
    std::size_t observations = 0u;
    std::size_t refusals = 0u, native_cases = 0u;
    const auto check = [&](const s_observation& row)
    {
        const auto word = row.word;
        const auto a = row.a, b = row.b, result = row.result;
        const bool accumulator = (word & 0x3fu) >= 0x1eu;
        constexpr unsigned fd = 3u;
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
            initial.m_fpu_acc = row.acc;
            initial.m_fpu_acc_overflow = 0u;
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
            initial.m_fpr[2] = (initial.m_fpr[2] & 0xffffffff00000000ULL) | b;
            ee_reference::s_cop1_local_state reference{};
            reference.revision = 0x30u;
            reference.acc = initial.m_fpu_acc;
            reference.acc_overflow = false;
            reference.fcr31 = prior_flags;
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                reference.fpr[reg] = static_cast<std::uint32_t>(initial.m_fpr[reg]);
            }
            auto expected_reference = reference;
            auto expected = initial;
            // Historical transcript observes only the destination word.
            // FCSR/latch are independently derived scoped state controls.
            expected.m_fcsr = (prior_flags & ~0xc000u) | row.cause |
                (row.cause >> 11u) | row.product_sticky;
            expected_reference.fcr31 = expected.m_fcsr;
            if (accumulator)
            {
                expected.m_fpu_acc = result;
                expected.m_fpu_acc_overflow = (row.cause & 0x8000u) != 0u ? 1u : 0u;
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
                std::fprintf(stderr, "Historical COP1 MAC reference mismatch word=%08x a=%08x b=%08x result=%08x\n",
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
                std::fprintf(stderr, "Historical COP1 MAC native mismatch word=%08x a=%08x b=%08x result=%08x\n",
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



    for (const auto& row : rows)
    {
        if (!check(row))
        {
            return false;
        }
        ++observations;
    }
    std::printf("cop1_historical_mac observations=%zu callback_refusals=%zu native=%zu new_native_fixtures=0\n",
        observations, refusals, native_cases);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native = 512u;
#else
    constexpr std::size_t expected_native = 0u;
#endif
    return observations == 128u && refusals == 512u && native_cases == expected_native;
}
}
