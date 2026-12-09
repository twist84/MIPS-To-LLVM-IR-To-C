#pragma once

#include "cop1_add_corpus.h"
#include "cop1_mul_corpus.h"

namespace cop1_acc_primitive_corpus
{
inline constexpr std::array<cop1_raw_corpus::s_layout, 6> layouts{{
    {1u, 2u, 0u}, {0u, 2u, 0u}, {1u, 0u, 0u},
    {0u, 0u, 0u}, {31u, 31u, 0u}, {1u, 2u, 3u}
}};

inline constexpr std::array<std::uint32_t, 3> initial_acc{
    0x3f800000u, 0x7fffffffu, 0xffffffffu
};

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (unsigned operation = 0u; operation < 3u; ++operation)
    {
        for (const auto& regs : layouts)
        {
            const auto word = (0x46000018u + operation) | (regs.ft << 16u) |
                (regs.fs << 11u) | (regs.fd << 6u);
            if (!visitor(operation, regs, word))
            {
                return false;
            }
        }
    }
    return true;
}

// Reuse the previously qualified, ordered FPR primitive corpus without
// duplicating numerical expectations. For a matching ADD/SUB row the
// independent reference supplies the result; the exact difference
// ledger supplies both words for the other rows.
struct s_operand
{
    std::uint32_t a, b;
    bool exact;
    std::uint32_t reference_bits, production_bits, cause;
};

template<typename t_visit>
bool visit_operands(unsigned operation, t_visit visitor)
{
    if (operation == 2u)
    {
        for (const auto& pair : cop1_mul_corpus::operands)
        {
            if (!visitor(s_operand{pair.a, pair.b, true, pair.reference_bits,
                pair.production_bits, pair.cause}))
            {
                return false;
            }
        }
    }
    else
    {
        for (const auto& pair : cop1_add_corpus::operands)
        {
            const auto* row = cop1_add_corpus::find_difference(operation, pair.a, pair.b);
            const auto cause = row != nullptr &&
                row->disposition == cop1_add_corpus::e_disposition::underflow ? 0x4000u : 0u;
            const auto operand = row == nullptr ? s_operand{pair.a, pair.b, false, 0u, 0u, 0u} :
                s_operand{pair.a, pair.b, true, row->reference_bits, row->production_bits, cause};
            if (!visitor(operand))
            {
                return false;
            }
        }
    }
    return true;
}
}
