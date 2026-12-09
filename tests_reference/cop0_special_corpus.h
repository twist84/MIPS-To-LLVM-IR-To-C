#pragma once

#include "scalar_corpus.h"

namespace cop0_special_corpus
{
template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const unsigned bank_index : {24u, 25u})
    {
        for (const unsigned selector : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u})
        {
            if ((bank_index == 24u && selector == 1u) ||
                (bank_index == 25u && selector != 0u && selector != 1u && selector != 3u))
            {
                continue;
            }
            for (const bool write : {false, true})
            {
                for (const unsigned rt : {0u, 3u, 31u})
                {
                    const auto word = 0x40000000u | (write ? 0x00800000u : 0u) |
                        (rt << 16u) | (bank_index << 11u) | selector;
                    if (!visitor(bank_index, selector, write, rt, word))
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
