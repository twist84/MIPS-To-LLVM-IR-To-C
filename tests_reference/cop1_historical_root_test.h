#pragma once

#include "cop1_sqrt_corpus.h"
#include "cop1_rsqrt_corpus.h"
#include <cstdio>

namespace
{
// Recorded raw result words, not flag observations or new hardware tests.
// Source: unknownbrackets/ps2autotests 97469ffbed8631277b94e28d01dabd702aa97ef3,
// tests/cpu/ee_fpu/sqrt.expected, blob f049b85750ccdb2cc274eea33017c72ffd0ecd9c.
// All raw operand rows in the reference's selected root subset.
// The one known mathematical mismatch is explicit; no historical flag inference.
bool compare_cop1_historical_root_overlap()
{
    struct s_sqrt_observation
    {
        std::uint32_t value, result;
    };
    struct s_rsqrt_observation
    {
        std::uint32_t a, b, result;
    };
    constexpr std::array<s_sqrt_observation, 10> sqrt_observations{{
        {0x00000000u, 0x00000000u},
        {0x80000000u, 0x00000000u},
        {0x3f800000u, 0x3f800000u},
        {0x40000000u, 0x3fb504f3u},
        {0x40400000u, 0x3fddb3d7u},
        {0x7fffffffu, 0x5fb504f3u},
        {0xffffffffu, 0x5fb504f3u},
        {0x7f800000u, 0x5f800000u},
        {0xff800000u, 0x5f800000u},
        {0x41c80000u, 0x40a00000u},
    }};
    constexpr std::array<s_rsqrt_observation, 22> rsqrt_observations{{
        {0x00000000u, 0x00000000u, 0x7fffffffu},
        {0x00000000u, 0x80000000u, 0x7fffffffu},
        {0x80000000u, 0x00000000u, 0xffffffffu},
        {0x80000000u, 0x80000000u, 0xffffffffu},
        {0x00000000u, 0x3f800000u, 0x00000000u},
        {0x3f800000u, 0x3f800000u, 0x3f800000u},
        {0x3f800000u, 0x00000000u, 0x7fffffffu},
        {0x40000000u, 0x40000000u, 0x3fb504f3u},
        {0x7fffffffu, 0x7fffffffu, 0x5fb504f2u},
        {0x40400000u, 0x3f800000u, 0x40400000u},
        {0x40400000u, 0x40400000u, 0x3fddb3d7u},
        {0x7fffffffu, 0xffffffffu, 0x5fb504f2u},
        {0xffffffffu, 0x7fffffffu, 0xdfb504f2u},
        {0xffffffffu, 0xffffffffu, 0xdfb504f2u},
        {0x7fffffffu, 0x00000000u, 0x7fffffffu},
        {0x00000000u, 0x7fffffffu, 0x00000000u},
        {0x00000000u, 0x7f800000u, 0x00000000u},
        {0x7f800000u, 0x7f800000u, 0x5f800000u},
        {0xff800000u, 0x7f800000u, 0xdf800000u},
        {0x3f800000u, 0x41c80000u, 0x3e4ccccdu},
        {0x40a00000u, 0x41c80000u, 0x3f800000u},
        {0x41c80000u, 0x41c80000u, 0x40a00000u},
    }};
    std::size_t sqrt_matches = 0u, rsqrt_matches = 0u, reference_differences = 0u;
    for (const auto& observation : sqrt_observations)
    {
        std::size_t found = 0u;
        for (const auto& row : cop1_sqrt_corpus::operands)
        {
            if (row.value == observation.value)
            {
                if (row.reference_bits != observation.result || row.production_bits != observation.result)
                {
                    return false;
                }
                ++found;
            }
        }
        if (found != 1u)
        {
            return false;
        }
        ++sqrt_matches;
    }
    for (const auto& observation : rsqrt_observations)
    {
        std::size_t found = 0u;
        for (const auto& row : cop1_rsqrt_corpus::operands)
        {
            if (row.a == observation.a && row.b == observation.b)
            {
                const bool known_difference = observation.a == 0x3f800000u &&
                    observation.b == 0x41c80000u && observation.result == 0x3e4ccccdu;
                const auto expected_reference = known_difference ? 0x3e4cccccu : observation.result;
                if (row.reference_bits != expected_reference || row.production_bits != observation.result)
                {
                    return false;
                }
                reference_differences += known_difference ? 1u : 0u;
                ++found;
            }
        }
        if (found != 1u)
        {
            return false;
        }
        ++rsqrt_matches;
    }
    std::printf("cop1_historical_root_ledger sqrt=%zu rsqrt=%zu reference_differences=%zu new_native_fixtures=0\n",
        sqrt_matches, rsqrt_matches, reference_differences);
    return sqrt_matches == 10u && rsqrt_matches == 22u && reference_differences == 1u;
}
}
