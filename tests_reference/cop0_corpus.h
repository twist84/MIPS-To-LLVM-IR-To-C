#pragma once

#include "scalar_corpus.h"

namespace cop0_corpus
{
inline constexpr std::array<unsigned, 7> indices{1u, 4u, 6u, 9u, 11u, 13u, 16u};

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const auto index : indices)
    {
        for (const bool write : {false, true})
        {
            for (const unsigned rt : {0u, 3u, 31u})
            {
                const auto word = 0x40000000u | (write ? 0x00800000u : 0u) |
                    (rt << 16u) | (index << 11u);
                if (!visitor(index, write, rt, word))
                {
                    return false;
                }
            }
        }
    }
    return true;
}
}
