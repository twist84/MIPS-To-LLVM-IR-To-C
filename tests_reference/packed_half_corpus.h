#pragma once

#include "scalar_corpus.h"
#include <string_view>

namespace packed_half_corpus
{
enum class e_kind { multiply, add, subtract, horizontal_add, horizontal_subtract };
struct s_operation
{
    std::string_view name;
    std::uint32_t selector;
    e_kind kind;
};
inline constexpr std::array<s_operation, 5> operations{{
    {"pmaddh", 0x70000409u, e_kind::add},
    {"pmsubh", 0x70000509u, e_kind::subtract},
    {"pmulth", 0x70000709u, e_kind::multiply},
    {"phmadh", 0x70000449u, e_kind::horizontal_add},
    {"phmsbh", 0x70000549u, e_kind::horizontal_subtract}}};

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
