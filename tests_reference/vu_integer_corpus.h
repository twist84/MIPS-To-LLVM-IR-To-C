#pragma once

#include <ee_reference/vu_state.hpp>

#include <array>
#include <cstdint>
#include <string_view>

namespace vu_integer_corpus
{
using op = ee_reference::e_vu_integer_op;

template<typename t_visitor>
void visit(t_visitor&& run)
{
    struct s_layout
    {
        unsigned is, it, id;
    };
    constexpr std::array<s_layout, 8> layouts{{
        {1u, 2u, 3u}, {1u, 2u, 1u}, {1u, 2u, 2u}, {15u, 15u, 15u},
        {0u, 2u, 3u}, {1u, 0u, 3u}, {1u, 2u, 0u}, {0u, 0u, 0u}
    }};
    constexpr std::array<std::uint16_t, 8> values{
        0u, 1u, 0x7fffu, 0x8000u, 0x8001u, 0xffffu, 0xaaaau, 0x5555u
    };
    constexpr std::array<unsigned, 12> immediates{
        0u, 1u, 0x7ffu, 0x800u, 0xfffu, 0x1000u, 0x1fffu, 0x2000u,
        0x3fffu, 0x4000u, 0x7ffeu, 0x7fffu
    };
    struct s_operation
    {
        op operation;
        std::uint32_t selector;
        std::string_view name;
    };
    constexpr std::array<s_operation, 4> binary{{
        {op::add, 0x30u, "iadd"}, {op::sub, 0x31u, "isub"},
        {op::bit_and, 0x34u, "iand"}, {op::bit_or, 0x35u, "ior"}
    }};
    for (const auto& regs : layouts)
    {
        for (const auto a : values)
        {
            for (const auto b : values)
            {
                for (const auto& entry : binary)
                {
                    const auto word = 0x80000000u | (regs.it << 16u) | (regs.is << 11u) |
                        (regs.id << 6u) | entry.selector;
                    run(entry.operation, entry.name, word, regs.is, regs.it, regs.id, a, b, 0, false);
                }
            }
            for (int immediate = -16; immediate <= 15; ++immediate)
            {
                const auto word = 0x80000032u | (regs.id << 16u) | (regs.is << 11u) |
                    ((static_cast<std::uint32_t>(immediate) & 31u) << 6u);
                run(op::addi, "iaddi", word, regs.is, regs.id, regs.id, a, 0u, immediate, true);
            }
            for (const auto immediate : immediates)
            {
                const auto fields = (regs.id << 16u) | (regs.is << 11u) |
                    ((immediate & 0x7800u) << 10u) | (immediate & 0x7ffu);
                run(op::addiu, "iaddiu", 0x10000000u | fields,
                    regs.is, regs.id, regs.id, a, 0u, static_cast<int>(immediate), true);
                run(op::subiu, "isubiu", 0x12000000u | fields,
                    regs.is, regs.id, regs.id, a, 0u, static_cast<int>(immediate), true);
            }
        }
    }
}
}
