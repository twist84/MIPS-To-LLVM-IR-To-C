#pragma once

#include "scalar_corpus.h"
#include <string_view>

namespace packed_div_corpus
{
struct s_operation
{
    std::string_view name;
    std::uint32_t selector;
    bool unsigned_operands, broadcast;
};
inline constexpr std::array<s_operation, 3> operations{{
    {"pdivw", 0x70000349u, false, false},
    {"pdivuw", 0x70000369u, true, false},
    {"pdivbw", 0x70000749u, false, true}}};
inline constexpr std::array<scalar_corpus::s_registers, 5> div_layouts{{
    {1u,2u,0u}, {1u,1u,0u}, {0u,2u,0u}, {1u,0u,0u}, {0u,0u,0u}}};

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const auto& op : operations)
    {
        for (const auto& regs : div_layouts)
        {
            if (!visitor(op, regs, op.selector | (regs.rs << 21u) | (regs.rt << 16u)))
            {
                return false;
            }
        }
    }
    return true;
}
}
