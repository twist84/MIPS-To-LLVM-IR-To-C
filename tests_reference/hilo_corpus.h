#pragma once

#include "scalar_corpus.h"
#include <string_view>

namespace hilo_corpus
{
struct s_operation
{
    std::string_view name;
    std::uint32_t selector;
    bool divide, unsigned_operands, bank1;
};
inline constexpr std::array<s_operation, 8> operations{{
    {"mult", 0x18u, false, false, false}, {"multu", 0x19u, false, true, false},
    {"mult1", 0x70000018u, false, false, true}, {"multu1", 0x70000019u, false, true, true},
    {"div", 0x1au, true, false, false}, {"divu", 0x1bu, true, true, false},
    {"div1", 0x7000001au, true, false, true}, {"divu1", 0x7000001bu, true, true, true}}};

template<typename t_visit>
bool visit(t_visit visitor)
{
    constexpr std::array<scalar_corpus::s_registers, 4> divide_layouts{{
        {1,2,0}, {1,1,0}, {0,2,0}, {1,0,0}}};
    for (const auto& op : operations)
    {
        const auto emit = [&](const auto& regs)
        {
            return visitor(op, regs, op.selector | (regs.rs << 21u) | (regs.rt << 16u) | (regs.rd << 11u));
        };
        if (op.divide)
        {
            for (const auto& regs : divide_layouts)
            {
                if (!emit(regs))
                {
                    return false;
                }
            }
        }
        else
        {
            for (const auto& regs : scalar_corpus::layouts)
            {
                if (!emit(regs))
                {
                    return false;
                }
            }
        }
    }
    return true;
}
}
