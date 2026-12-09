#pragma once

#include <array>
#include <cstdint>

namespace cop1_convert_corpus
{
struct s_layout
{
    unsigned fs, fd, ft;
};

constexpr std::array<s_layout, 6> layouts{{
    {1u, 2u, 0u}, {0u, 2u, 0u}, {1u, 0u, 0u},
    {0u, 0u, 0u}, {31u, 31u, 0u}, {1u, 2u, 3u}
}};

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const auto selector : {0x46800020u, 0x46000024u})
    {
        for (const auto& regs : layouts)
        {
            const auto word = selector | (regs.ft << 16u) |
                (regs.fs << 11u) | (regs.fd << 6u);
            if (!visitor(selector == 0x46800020u, regs, word))
            {
                return false;
            }
        }
    }
    return true;
}

// Signed power boundaries use unsigned modular arithmetic, including
// INT_MIN and INT_MAX. Duplicate observations are deliberate.
template<typename t_visit>
bool visit_values(bool from_integer, t_visit visitor)
{
    if (from_integer)
    {
        for (unsigned bit = 0u; bit < 32u; ++bit)
        {
            for (unsigned offset = 0u; offset < 5u; ++offset)
            {
                const auto magnitude = (std::uint32_t{1} << bit) + offset - 2u;
                if (!visitor(magnitude) || !visitor(0u - magnitude))
                {
                    return false;
                }
            }
        }
        std::uint32_t value = 0x7319b58du;
        for (unsigned index = 0u; index < 256u; ++index)
        {
            value ^= value << 13u;
            value ^= value >> 17u;
            value ^= value << 5u;
            if (!visitor(value))
            {
                return false;
            }
        }
    }
    else
    {
        constexpr std::array<std::uint32_t, 8> fractions{
            0u, 1u, 2u, 0x3fffffu, 0x400000u, 0x400001u, 0x7ffffeu, 0x7fffffu
        };
        for (unsigned sign = 0u; sign < 2u; ++sign)
        {
            for (unsigned exponent = 0u; exponent < 256u; ++exponent)
            {
                for (const auto fraction : fractions)
                {
                    if (!visitor((sign << 31u) | (exponent << 23u) | fraction))
                    {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}
}
