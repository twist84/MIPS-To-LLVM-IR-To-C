#pragma once

#include "scalar_corpus.h"
#include <string_view>

namespace packed_bank_corpus
{
enum class e_kind { read_hi, read_lo, write_hi, write_lo, lw, uw, slw, lh, sh, write_lw };
struct s_operation
{
    std::string_view name;
    std::uint32_t selector;
    e_kind kind;
    bool write;
};
inline constexpr std::array<s_operation, 10> operations{{
    {"pmfhi", 0x70000209u, e_kind::read_hi, false},
    {"pmflo", 0x70000249u, e_kind::read_lo, false},
    {"pmthi", 0x70000229u, e_kind::write_hi, true},
    {"pmtlo", 0x70000269u, e_kind::write_lo, true},
    {"pmfhl", 0x70000030u, e_kind::lw, false},
    {"pmfhl", 0x70000070u, e_kind::uw, false},
    {"pmfhl", 0x700000b0u, e_kind::slw, false},
    {"pmfhl", 0x700000f0u, e_kind::lh, false},
    {"pmfhl", 0x70000130u, e_kind::sh, false},
    {"pmthl", 0x70000031u, e_kind::write_lw, true}}};

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const auto& op : operations)
    {
        for (const auto reg : {0u, 3u, 31u})
        {
            const scalar_corpus::s_registers regs = op.write ?
                scalar_corpus::s_registers{reg, 0u, 0u} : scalar_corpus::s_registers{0u, 0u, reg};
            if (!visitor(op, regs, op.selector | (regs.rs << 21u) | (regs.rd << 11u)))
            {
                return false;
            }
        }
    }
    return true;
}
}
