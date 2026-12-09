#pragma once

#include "scalar_corpus.h"
#include <string_view>

namespace hilo_accumulate_corpus
{
enum class e_kind { accumulate, read, write };
struct s_operation
{
    std::string_view name;
    std::uint32_t selector;
    e_kind kind;
    bool unsigned_operands, bank1, high;
};
inline constexpr std::array<s_operation, 12> operations{{
    {"madd", 0x70000000u, e_kind::accumulate, false, false, false},
    {"maddu", 0x70000001u, e_kind::accumulate, true, false, false},
    {"madd1", 0x70000020u, e_kind::accumulate, false, true, false},
    {"maddu1", 0x70000021u, e_kind::accumulate, true, true, false},
    {"mfhi", 0x10u, e_kind::read, false, false, true},
    {"mflo", 0x12u, e_kind::read, false, false, false},
    {"mfhi1", 0x70000010u, e_kind::read, false, true, true},
    {"mflo1", 0x70000012u, e_kind::read, false, true, false},
    {"mthi", 0x11u, e_kind::write, false, false, true},
    {"mtlo", 0x13u, e_kind::write, false, false, false},
    {"mthi1", 0x70000011u, e_kind::write, false, true, true},
    {"mtlo1", 0x70000013u, e_kind::write, false, true, false}}};

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const auto& op : operations)
    {
        const auto emit = [&](const scalar_corpus::s_registers& regs)
        {
            return visitor(op, regs, op.selector | (regs.rs << 21u) | (regs.rt << 16u) | (regs.rd << 11u));
        };
        if (op.kind == e_kind::accumulate)
        {
            for (const auto& regs : scalar_corpus::layouts)
            {
                if (!emit(regs))
                {
                    return false;
                }
            }
        }
        else
        {
            for (const auto reg : {0u, 31u})
            {
                const scalar_corpus::s_registers regs = op.kind == e_kind::read ?
                    scalar_corpus::s_registers{0u, 0u, reg} : scalar_corpus::s_registers{reg, 0u, 0u};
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
