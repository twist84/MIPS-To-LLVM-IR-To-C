#pragma once

#include "cop1_raw_corpus.h"

namespace cop1_mul_corpus
{
struct s_pair
{
    std::uint32_t a, b, reference_bits, production_bits, cause;
};

// Production MUL helper e358f0cd33d9ef4df1000cb0e1c7b12497f5a4d7,
// extracted unchanged and compiled Clang O0/O3. Reference values
// are the independent mathematical source projection, checked against
// actual pinned reference retirement by the integrated harness.
inline constexpr std::array<s_pair, 53> operands{{
    {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0u},
    {0x80000000u, 0x00000000u, 0x80000000u, 0x80000000u, 0u},
    {0x00000000u, 0x80000000u, 0x80000000u, 0x80000000u, 0u},
    {0x00000001u, 0xbf800000u, 0x80000000u, 0x80000000u, 0u},
    {0xbf800000u, 0x00000001u, 0x80000000u, 0x80000000u, 0u},
    {0x807fffffu, 0x7fffffffu, 0x80000000u, 0x80000000u, 0u},
    {0x7fffffffu, 0x807fffffu, 0x80000000u, 0x80000000u, 0u},
    {0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0u},
    {0x3f800000u, 0xbf800000u, 0xbf800000u, 0xbf800000u, 0u},
    {0xbf800000u, 0x3f800000u, 0xbf800000u, 0xbf800000u, 0u},
    {0x3f800000u, 0x43018000u, 0x43018000u, 0x43017fffu, 0u},
    {0x43018000u, 0x3f800000u, 0x43018000u, 0x43018000u, 0u},
    {0x3f800001u, 0x3f808000u, 0x3f808001u, 0x3f808001u, 0u},
    {0x3f808000u, 0x3f800001u, 0x3f808001u, 0x3f808001u, 0u},
    {0x3f800001u, 0x3f800001u, 0x3f800002u, 0x3f800002u, 0u},
    {0x3fffffffu, 0x3fffffffu, 0x407ffffeu, 0x407ffffeu, 0u},
    {0x3fc00000u, 0x3fc00000u, 0x40100000u, 0x40100000u, 0u},
    {0x00800000u, 0x3f800000u, 0x00800000u, 0x00800000u, 0u},
    {0x3f800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0u},
    {0x00800000u, 0x3f000000u, 0x00000000u, 0x00000000u, 0x4000u},
    {0x3f000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x4000u},
    {0x80800000u, 0x3f000000u, 0x80000000u, 0x80000000u, 0x4000u},
    {0x3f000000u, 0x80800000u, 0x80000000u, 0x80000000u, 0x4000u},
    {0x00800001u, 0x3f7fffffu, 0x00800000u, 0x00800000u, 0u},
    {0x3f7fffffu, 0x00800001u, 0x00800000u, 0x00800000u, 0u},
    {0x7fffffffu, 0x40000000u, 0x7fffffffu, 0x7fffffffu, 0x8000u},
    {0x40000000u, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x8000u},
    {0xffffffffu, 0x40000000u, 0xffffffffu, 0xffffffffu, 0x8000u},
    {0x40000000u, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0x8000u},
    {0x7f800000u, 0x3f800000u, 0x7f800000u, 0x7f800000u, 0u},
    {0x3f800000u, 0x7f800000u, 0x7f800000u, 0x7f800000u, 0u},
    {0x7f800001u, 0x3f800001u, 0x7f800002u, 0x7f800002u, 0u},
    {0x3f800001u, 0x7f800001u, 0x7f800002u, 0x7f800002u, 0u},
    {0x7f800000u, 0x00800000u, 0x40800000u, 0x40800000u, 0u},
    {0x00800000u, 0x7f800000u, 0x40800000u, 0x40800000u, 0u},
    {0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x7fffffffu, 0x8000u},
    {0x00800000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x4000u},
    {0x3f812345u, 0x3f876543u, 0x3f88995cu, 0x3f88995cu, 0u},
    {0x3f876543u, 0x3f812345u, 0x3f88995cu, 0x3f88995cu, 0u},
    {0x3f800001u, 0xbf808000u, 0xbf808001u, 0xbf808001u, 0u},
    {0xbf808000u, 0x3f800001u, 0xbf808001u, 0xbf808001u, 0u},
    {0x3f800000u, 0x3f800001u, 0x3f800001u, 0x3f800001u, 0u},
    {0x3f800001u, 0x3f800000u, 0x3f800001u, 0x3f800001u, 0u},
    {0x3f800000u, 0x7fffffffu, 0x7fffffffu, 0x7ffffffeu, 0u},
    {0x7fffffffu, 0x3f800000u, 0x7fffffffu, 0x7fffffffu, 0u},
    {0x3fb510e5u, 0x3fb5b882u, 0x40008772u, 0x40008772u, 0u},
    {0x3fb5b882u, 0x3fb510e5u, 0x40008772u, 0x40008771u, 0u},
    {0x3fdeb7fdu, 0x3f924ba3u, 0x3ffe8d78u, 0x3ffe8d78u, 0u},
    {0x3f924ba3u, 0x3fdeb7fdu, 0x3ffe8d78u, 0x3ffe8d77u, 0u},
    {0x3fa5a8bbu, 0x3fe327b4u, 0x4012fe4fu, 0x4012fe4eu, 0u},
    {0x3fe327b4u, 0x3fa5a8bbu, 0x4012fe4fu, 0x4012fe4fu, 0u},
    {0x3fc14c54u, 0x3f87cf91u, 0x3fcd17f5u, 0x3fcd17f4u, 0u},
    {0x3f87cf91u, 0x3fc14c54u, 0x3fcd17f5u, 0x3fcd17f5u, 0u},
}};

constexpr bool check_inventory()
{
    unsigned differences = 0u, asymmetric_orders = 0u;
    for (const auto& pair : operands)
    {
        unsigned identical = 0u, reversed = 0u;
        for (const auto& other : operands)
        {
            if (pair.a == other.a && pair.b == other.b)
            {
                ++identical;
            }
            if (pair.a == other.b && pair.b == other.a)
            {
                ++reversed;
                if (pair.reference_bits != other.reference_bits || pair.cause != other.cause)
                {
                    return false;
                }
                if (pair.production_bits != other.production_bits)
                {
                    ++asymmetric_orders;
                }
            }
        }
        if (identical != 1u || reversed != 1u)
        {
            return false;
        }
        if (pair.reference_bits != pair.production_bits)
        {
            if (pair.cause != 0u || pair.reference_bits != pair.production_bits + 1u)
            {
                return false;
            }
            ++differences;
        }
    }
    return differences == 6u && asymmetric_orders == 12u;
}
static_assert(check_inventory());

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const auto& regs : cop1_raw_corpus::binary_layouts)
    {
        const auto word = 0x46000002u | (regs.ft << 16u) |
            (regs.fs << 11u) | (regs.fd << 6u);
        if (!visitor(regs, word))
        {
            return false;
        }
    }
    return true;
}
}
