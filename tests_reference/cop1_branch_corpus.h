#pragma once

#include "cop1_flags_chain_corpus.h"

namespace cop1_branch_corpus
{
constexpr std::uint32_t branch_word(unsigned selector, std::uint16_t offset)
{
    return 0x45000000u | (selector << 16u) | offset;
}

struct s_fixture
{
    unsigned selector, prelude, slot;
    std::uint16_t offset;
};

constexpr std::uint32_t prelude_word(unsigned prelude)
{
    // C.F clears FCC0; C.EQ f1,f1 sets it. Zero means no prelude.
    return prelude == 1u ? cop1_flags_chain_corpus::encode(0x30u, 1u, 1u) :
        cop1_flags_chain_corpus::encode(0x32u, 1u, 1u);
}

constexpr std::uint32_t slot_word(unsigned slot)
{
    // MOV.S f3,f1 or CTC1 r11,FCR31.
    return slot == 0u ? cop1_flags_chain_corpus::encode(6u, 1u, 0u, 3u) :
        cop1_flags_chain_corpus::transfer(6u, 11u);
}

constexpr unsigned fixture_count = 48u;
template<typename t_visit>
bool visit(t_visit visitor)
{
    unsigned index = 0u;
    for (unsigned selector = 0u; selector < 4u; ++selector)
    {
        for (unsigned prelude = 0u; prelude < 3u; ++prelude)
        {
            for (unsigned slot = 0u; slot < 2u; ++slot)
            {
                for (const std::uint16_t offset : std::array<std::uint16_t, 2>{4u, 0xfffcu})
                {
                    if (!visitor(index++, s_fixture{selector, prelude, slot, offset}))
                    {
                        return false;
                    }
                }
            }
        }
    }
    return index == fixture_count;
}
}
