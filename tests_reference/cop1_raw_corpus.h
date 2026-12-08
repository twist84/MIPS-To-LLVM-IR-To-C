#pragma once

#include <array>
#include <cstdint>

namespace cop1_raw_corpus
{
struct s_layout
{
    unsigned fs, ft, fd;
};

constexpr bool is_unary(unsigned funct)
{
    return funct >= 5u && funct <= 7u;
}

constexpr bool is_compare(unsigned funct)
{
    return funct >= 0x30u;
}

constexpr std::array<s_layout, 4> unary_layouts{{
    {1u, 0u, 2u}, {0u, 0u, 2u}, {1u, 0u, 0u}, {0u, 0u, 0u}
}};
constexpr std::array<s_layout, 6> binary_layouts{{
    {1u, 2u, 3u}, {0u, 2u, 3u}, {1u, 0u, 3u},
    {1u, 2u, 1u}, {1u, 2u, 2u}, {0u, 0u, 0u}
}};
constexpr std::array<s_layout, 4> compare_layouts{{
    {1u, 2u, 0u}, {0u, 2u, 0u}, {1u, 0u, 0u}, {0u, 0u, 0u}
}};

template<typename t_visit>
bool visit(t_visit visitor)
{
    const auto visit_layouts = [&](unsigned funct, const auto& registers)
    {
        for (const auto& regs : registers)
        {
            const auto word = 0x46000000u | (regs.ft << 16u) |
                (regs.fs << 11u) | (regs.fd << 6u) | funct;
            if (!visitor(funct, regs, word))
            {
                return false;
            }
        }
        return true;
    };
    for (const unsigned funct : {5u, 6u, 7u})
    {
        if (!visit_layouts(funct, unary_layouts))
        {
            return false;
        }
    }
    for (const unsigned funct : {0x28u, 0x29u})
    {
        if (!visit_layouts(funct, binary_layouts))
        {
            return false;
        }
    }
    for (const unsigned funct : {0x30u, 0x32u, 0x34u, 0x36u})
    {
        if (!visit_layouts(funct, compare_layouts))
        {
            return false;
        }
    }
    return true;
}
}
