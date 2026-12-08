#pragma once

#include "scalar_corpus.h"
#include <string_view>

namespace packed_corpus
{
struct s_operation
{
    std::string_view name;
    std::uint32_t selector;
    unsigned width;
};
inline constexpr std::array<s_operation, 22> operations{{
    {"paddw", 0x70000008u, 32u}, {"psubw", 0x70000048u, 32u},
    {"paddh", 0x70000108u, 16u}, {"psubh", 0x70000148u, 16u},
    {"paddb", 0x70000208u, 8u}, {"psubb", 0x70000248u, 8u},
    {"paddsw", 0x70000408u, 32u}, {"psubsw", 0x70000448u, 32u},
    {"paddsh", 0x70000508u, 16u}, {"psubsh", 0x70000548u, 16u},
    {"paddsb", 0x70000608u, 8u}, {"psubsb", 0x70000648u, 8u},
    {"padduw", 0x70000428u, 32u}, {"psubuw", 0x70000468u, 32u},
    {"padduh", 0x70000528u, 16u}, {"psubuh", 0x70000568u, 16u},
    {"paddub", 0x70000628u, 8u}, {"psubub", 0x70000668u, 8u},
    {"pand", 0x70000489u, 64u}, {"por", 0x700004a9u, 64u},
    {"pxor", 0x700004c9u, 64u}, {"pnor", 0x700004e9u, 64u}}};

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const auto& op : operations)
    {
        for (const auto& regs : scalar_corpus::layouts)
        {
            if (!visitor(op, regs, op.selector | (regs.rs << 21u) |
                (regs.rt << 16u) | (regs.rd << 11u)))
            {
                return false;
            }
        }
    }
    return true;
}
}
