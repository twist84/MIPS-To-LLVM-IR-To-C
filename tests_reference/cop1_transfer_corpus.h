#pragma once

#include "scalar_corpus.h"

namespace cop1_transfer_corpus
{
constexpr bool admitted(unsigned format, unsigned fs)
{
    return format != 6u || fs == 0u || fs == 31u;
}

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const unsigned format : {0u, 2u, 4u, 6u})
    {
        for (unsigned fs = 0u; fs < 32u; ++fs)
        {
            if ((format == 0u || format == 4u) && fs != 0u && fs != 3u && fs != 31u)
            {
                continue;
            }
            for (const unsigned rt : {0u, 3u, 31u})
            {
                const auto word = 0x44000000u | (format << 21u) | (rt << 16u) | (fs << 11u);
                if (!visitor(format, fs, rt, word))
                {
                    return false;
                }
            }
        }
    }
    return true;
}
}
