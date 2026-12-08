#pragma once

#include "scalar_corpus.h"
#include <string_view>

namespace packed_word_corpus
{
enum class e_kind { multiply, add, subtract };
struct s_operation
{
    std::string_view name;
    std::uint32_t selector;
    e_kind kind;
    bool unsigned_operands;
};
inline constexpr std::array<s_operation, 5> operations{{
    {"pmultw", 0x70000309u, e_kind::multiply, false},
    {"pmultuw", 0x70000329u, e_kind::multiply, true},
    {"pmaddw", 0x70000009u, e_kind::add, false},
    {"pmsubw", 0x70000109u, e_kind::subtract, false},
    {"pmadduw", 0x70000029u, e_kind::add, true}}};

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
