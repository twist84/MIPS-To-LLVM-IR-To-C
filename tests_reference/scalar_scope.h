#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace scalar_scope
{
struct s_operation
{
    std::string_view name;
    std::uint32_t selector;
    bool callback;
    enum class e_form { shift, variable, immediate, lui, register_trap } form;
};
using f = s_operation::e_form;
inline constexpr std::array<s_operation, 29> operations{{
    {"sll", 0x00u, true, f::shift}, {"srl", 0x02u, true, f::shift},
    {"sra", 0x03u, true, f::shift}, {"sllv", 0x04u, false, f::variable},
    {"srlv", 0x06u, false, f::variable}, {"srav", 0x07u, false, f::variable},
    {"dsllv", 0x14u, false, f::variable}, {"dsrlv", 0x16u, false, f::variable},
    {"dsrav", 0x17u, false, f::variable}, {"dsll", 0x38u, false, f::shift},
    {"dsrl", 0x3au, false, f::shift}, {"dsra", 0x3bu, false, f::shift},
    {"dsll32", 0x3cu, false, f::shift}, {"dsrl32", 0x3eu, false, f::shift},
    {"dsra32", 0x3fu, false, f::shift},
    {"addiu", 0x24000000u, true, f::immediate}, {"daddiu", 0x64000000u, true, f::immediate},
    {"slti", 0x28000000u, true, f::immediate}, {"sltiu", 0x2c000000u, true, f::immediate},
    {"andi", 0x30000000u, true, f::immediate}, {"ori", 0x34000000u, true, f::immediate},
    {"xori", 0x38000000u, true, f::immediate}, {"lui", 0x3c000000u, true, f::lui},
    {"addi", 0x20000000u, false, f::immediate}, {"daddi", 0x60000000u, false, f::immediate},
    {"add", 0x20u, false, f::register_trap}, {"sub", 0x22u, false, f::register_trap},
    {"dadd", 0x2cu, false, f::register_trap}, {"dsub", 0x2eu, false, f::register_trap}}};

constexpr std::uint32_t encode(const s_operation& op, unsigned source, unsigned dest, unsigned field)
{
    if (op.form == f::shift)
    {
        return op.selector | (source << 16u) | (dest << 11u) | (field << 6u);
    }
    if (op.form == f::immediate || op.form == f::lui)
    {
        return op.selector | (source << 21u) | (dest << 16u) | field;
    }
    return op.selector | (source << 21u) | (2u << 16u) | (dest << 11u);
}

template<typename t_visit>
bool visit(t_visit visitor)
{
    constexpr std::array shifts{0u, 1u, 16u, 31u};
    constexpr std::array immediates{0u, 1u, 0x7fffu, 0x8000u, 0xffffu};
    constexpr std::array<std::array<unsigned, 2>, 4> scope_layouts{{{1,3}, {1,1}, {0,3}, {1,0}}};
    for (const auto& op : operations)
    {
        if (!op.callback)
        {
            if (!visitor(op, encode(op, 1u, 3u, 1u)))
            {
                return false;
            }
            continue;
        }
        if (op.form == f::lui)
        {
            for (const auto field : immediates)
            {
                for (const auto dest : {0u, 3u})
                {
                    if (!visitor(op, encode(op, 0u, dest, field)))
                    {
                        return false;
                    }
                }
            }
        }
        else
        {
            for (const auto& layout : scope_layouts)
            {
                const auto fields = op.form == f::shift ? shifts.size() : immediates.size();
                for (std::size_t i = 0u; i < fields; ++i)
                {
                    const auto field = op.form == f::shift ? shifts[i] : immediates[i];
                    if (!visitor(op, encode(op, layout[0], layout[1], field)))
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
