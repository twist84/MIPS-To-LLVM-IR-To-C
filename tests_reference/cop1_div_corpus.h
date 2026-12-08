#pragma once

#include "cop1_raw_corpus.h"

namespace cop1_div_corpus
{
struct s_pair
{
    std::uint32_t a, b, reference_bits, production_bits, cause;
};

// Production quotient and radix step from pinned helper
// a50c0507889cdf838420d914a1c6a9cd222dcb9f, compiled unchanged
// at O0/O3. Reference words are source-derived mathematical
// projections, asserted against actual reference retirement.
inline constexpr std::array<s_pair, 45> operands{{
    {0x00000000u, 0x00000000u, 0x7fffffffu, 0x7fffffffu, 0x20000u},
    {0x80000000u, 0x00000000u, 0xffffffffu, 0xffffffffu, 0x20000u},
    {0x00000000u, 0x80000000u, 0xffffffffu, 0xffffffffu, 0x20000u},
    {0x80000000u, 0x80000000u, 0x7fffffffu, 0x7fffffffu, 0x20000u},
    {0x00000001u, 0x807fffffu, 0xffffffffu, 0xffffffffu, 0x20000u},
    {0x807fffffu, 0x00000001u, 0xffffffffu, 0xffffffffu, 0x20000u},
    {0x3f800000u, 0x00000000u, 0x7fffffffu, 0x7fffffffu, 0x10000u},
    {0x3f800000u, 0x80000000u, 0xffffffffu, 0xffffffffu, 0x10000u},
    {0xbf800000u, 0x00000000u, 0xffffffffu, 0xffffffffu, 0x10000u},
    {0xbf800000u, 0x80000000u, 0x7fffffffu, 0x7fffffffu, 0x10000u},
    {0x3f800000u, 0x007fffffu, 0x7fffffffu, 0x7fffffffu, 0x10000u},
    {0x3f800000u, 0x807fffffu, 0xffffffffu, 0xffffffffu, 0x10000u},
    {0x00000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0x00000u},
    {0x80000000u, 0x3f800000u, 0x80000000u, 0x80000000u, 0x00000u},
    {0x00000001u, 0xbf800000u, 0x80000000u, 0x80000000u, 0x00000u},
    {0x807fffffu, 0xbf800000u, 0x00000000u, 0x00000000u, 0x00000u},
    {0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x00000u},
    {0xbf800000u, 0xbf800000u, 0x3f800000u, 0x3f800000u, 0x00000u},
    {0x3f800000u, 0xbf800000u, 0xbf800000u, 0xbf800000u, 0x00000u},
    {0xbf800000u, 0x3f800000u, 0xbf800000u, 0xbf800000u, 0x00000u},
    {0x3f800000u, 0x40400000u, 0x3eaaaaaau, 0x3eaaaaabu, 0x00000u},
    {0x40400000u, 0x3f800000u, 0x40400000u, 0x40400000u, 0x00000u},
    {0x3f800000u, 0x40a00000u, 0x3e4cccccu, 0x3e4ccccdu, 0x00000u},
    {0x40a00000u, 0x3f800000u, 0x40a00000u, 0x40a00000u, 0x00000u},
    {0x00800000u, 0x40000000u, 0x00000000u, 0x00000000u, 0x00000u},
    {0x80800000u, 0x40000000u, 0x80000000u, 0x80000000u, 0x00000u},
    {0x00800000u, 0x3f800000u, 0x00800000u, 0x00800000u, 0x00000u},
    {0x7fffffffu, 0x3f000000u, 0x7fffffffu, 0x7fffffffu, 0x00000u},
    {0xffffffffu, 0x3f000000u, 0xffffffffu, 0xffffffffu, 0x00000u},
    {0x7fffffffu, 0x3f800000u, 0x7fffffffu, 0x7fffffffu, 0x00000u},
    {0x7f800000u, 0x7f800000u, 0x3f800000u, 0x3f800000u, 0x00000u},
    {0x7fffffffu, 0x7fffffffu, 0x3f800000u, 0x3f800000u, 0x00000u},
    {0x00800000u, 0x00800000u, 0x3f800000u, 0x3f800000u, 0x00000u},
    {0x7fffffffu, 0x00800000u, 0x7fffffffu, 0x7fffffffu, 0x00000u},
    {0x00800000u, 0x7fffffffu, 0x00000000u, 0x00000000u, 0x00000u},
    {0x3f800001u, 0x3f800000u, 0x3f800001u, 0x3f800001u, 0x00000u},
    {0x3f800000u, 0x3f800001u, 0x3f7ffffeu, 0x3f7fffffu, 0x00000u},
    {0x3fa44558u, 0x3fb08d16u, 0x3f6e318eu, 0x3f6e318fu, 0x00000u},
    {0x3f9bed75u, 0x3fd1af39u, 0x3f3e5e81u, 0x3f3e5e82u, 0x00000u},
    {0x3f9a638bu, 0x3fff22a0u, 0x3f1ae980u, 0x3f1ae981u, 0x00000u},
    {0x3fba4a10u, 0x3f9f74bbu, 0x3f958a36u, 0x3f958a37u, 0x00000u},
    {0x3fddad31u, 0x3fc2540fu, 0x3f92037fu, 0x3f920380u, 0x00000u},
    {0x3f8ef4fau, 0x3fc7bc58u, 0x3f373a1cu, 0x3f373a1du, 0x00000u},
    {0x3fc541ccu, 0x3f8cc052u, 0x3fb362fcu, 0x3fb362fdu, 0x00000u},
    {0x3f840e8au, 0x3fc6ec40u, 0x3f29f2afu, 0x3f29f2b0u, 0x00000u},
}};

constexpr bool check_inventory()
{
    unsigned matches = 0u, differences = 0u, divide_zero = 0u, invalid = 0u;
    for (const auto& pair : operands)
    {
        unsigned duplicates = 0u;
        for (const auto& other : operands)
        {
            if (pair.a == other.a && pair.b == other.b)
            {
                ++duplicates;
            }
        }
        if (duplicates != 1u)
        {
            return false;
        }
        const bool numerator_zero = (pair.a & 0x7f800000u) == 0u;
        const bool denominator_zero = (pair.b & 0x7f800000u) == 0u;
        const auto cause = denominator_zero ? (numerator_zero ? 0x20000u : 0x10000u) : 0u;
        if (pair.cause != cause)
        {
            return false;
        }
        if (pair.reference_bits == pair.production_bits)
        {
            ++matches;
        }
        else
        {
            if (cause != 0u || pair.production_bits != pair.reference_bits + 1u)
            {
                return false;
            }
            ++differences;
        }
        if (cause == 0x10000u)
        {
            ++divide_zero;
        }
        if (cause == 0x20000u)
        {
            ++invalid;
        }
    }
    return matches == 34u && differences == 11u && divide_zero == 6u && invalid == 6u;
}
static_assert(check_inventory());

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const auto& regs : cop1_raw_corpus::binary_layouts)
    {
        const auto word = 0x46000003u | (regs.ft << 16u) |
            (regs.fs << 11u) | (regs.fd << 6u);
        if (!visitor(regs, word))
        {
            return false;
        }
    }
    return true;
}
}
