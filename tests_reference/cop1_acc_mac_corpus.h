#pragma once

#include "cop1_acc_primitive_corpus.h"
#include "cop1_mac_corpus.h"

namespace cop1_acc_mac_corpus
{
// Reuse the hosted-qualified ordered MAC results and causes. Only
// the destination and overflow-latch write policy differ.
template<typename t_visit>
bool visit(t_visit visitor)
{
    for (unsigned operation = 0u; operation < 2u; ++operation)
    {
        for (const auto& regs : cop1_acc_primitive_corpus::layouts)
        {
            const auto word = (0x4600001eu + operation) | (regs.ft << 16u) |
                (regs.fs << 11u) | (regs.fd << 6u);
            if (!visitor(operation, regs, word))
            {
                return false;
            }
        }
    }
    return true;
}
}
