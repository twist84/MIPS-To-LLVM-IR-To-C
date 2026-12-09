#pragma once

#include "cop1_raw_corpus.h"

namespace cop1_add_corpus
{
struct s_pair
{
    std::uint32_t a, b;
};

inline constexpr std::array<s_pair, 46> operands{{
    {0x00000000u, 0x00000000u},
    {0x80000000u, 0x80000000u},
    {0x80000000u, 0x00000000u},
    {0x00000000u, 0x80000000u},
    {0x00000001u, 0x807fffffu},
    {0x807fffffu, 0x80000001u},
    {0x3f800000u, 0x3f800000u},
    {0x3f800000u, 0xbf800000u},
    {0x3f800001u, 0xbf800000u},
    {0x3f800001u, 0x3f800000u},
    {0x00800001u, 0x80800000u},
    {0x00800000u, 0x80800000u},
    {0x00800002u, 0x80800000u},
    {0x00800003u, 0x80800000u},
    {0x00800000u, 0x00800003u},
    {0x7fffffffu, 0x7fffffffu},
    {0xffffffffu, 0xffffffffu},
    {0x7f800000u, 0x7f800000u},
    {0x7f800000u, 0xff800000u},
    {0x7fffffffu, 0x7f800000u},
    {0x3f800000u, 0x00000001u},
    {0x3f800000u, 0x80000001u},
    {0x3f800000u, 0x3f400001u},
    {0x3f800000u, 0xbf400001u},
    {0x3f400001u, 0x3f800000u},
    {0x3f800000u, 0x3ec00001u},
    {0x3f800000u, 0xbec00001u},
    {0x3ec00001u, 0x3f800000u},
    {0x3f800000u, 0x34400001u},
    {0x3f800000u, 0xb4400001u},
    {0x34400001u, 0x3f800000u},
    {0x3f800000u, 0x33c00001u},
    {0x3f800000u, 0xb3c00001u},
    {0x33c00001u, 0x3f800000u},
    {0x3f800000u, 0x33400001u},
    {0x3f800000u, 0xb3400001u},
    {0x33400001u, 0x3f800000u},
    {0x3f800000u, 0x32c00001u},
    {0x3f800000u, 0xb2c00001u},
    {0x32c00001u, 0x3f800000u},
    {0x3f800000u, 0x1fc00001u},
    {0x3f800000u, 0x9fc00001u},
    {0x1fc00001u, 0x3f800000u},
    {0x3f800000u, 0x00c00001u},
    {0x3f800000u, 0x80c00001u},
    {0x00c00001u, 0x3f800000u},
}};

enum class e_disposition { match, alignment, underflow };

// Exact directed differences: production helper blob
// 1aaf7a808aced6a7042f52c15169e4caa417ca9d executed unchanged at
// O0/O3, reference words projected from pinned mathematical source.
// The integrated test checks the actual independent reference result.
// No wildcard/tolerance or generic mismatch acceptance.
struct s_difference
{
    unsigned operation;
    std::uint32_t a, b, reference_bits, production_bits;
    e_disposition disposition;
};

inline constexpr std::array<s_difference, 23> differences{{
    {0u, 0x00800003u, 0x80800000u, 0x00000000u, 0x00400000u, e_disposition::underflow},
    {0u, 0x3f800000u, 0xbec00001u, 0x3f1fffffu, 0x3f200000u, e_disposition::alignment},
    {0u, 0x3f800000u, 0xb4400001u, 0x3f7ffffcu, 0x3f7ffffdu, e_disposition::alignment},
    {0u, 0x3f800000u, 0xb3c00001u, 0x3f7ffffeu, 0x3f7fffffu, e_disposition::alignment},
    {0u, 0x3f800000u, 0xb3400001u, 0x3f7fffffu, 0x3f800000u, e_disposition::alignment},
    {0u, 0x3f800000u, 0xb2c00001u, 0x3f7fffffu, 0x3f800000u, e_disposition::alignment},
    {0u, 0x3f800000u, 0x9fc00001u, 0x3f7fffffu, 0x3f800000u, e_disposition::alignment},
    {0u, 0x3f800000u, 0x80c00001u, 0x3f7fffffu, 0x3f800000u, e_disposition::alignment},
    {1u, 0x00800000u, 0x00800003u, 0x80000000u, 0x80400000u, e_disposition::underflow},
    {1u, 0x3f800000u, 0x3ec00001u, 0x3f1fffffu, 0x3f200000u, e_disposition::alignment},
    {1u, 0x3ec00001u, 0x3f800000u, 0xbf1fffffu, 0xbf200000u, e_disposition::alignment},
    {1u, 0x3f800000u, 0x34400001u, 0x3f7ffffcu, 0x3f7ffffdu, e_disposition::alignment},
    {1u, 0x34400001u, 0x3f800000u, 0xbf7ffffcu, 0xbf7ffffdu, e_disposition::alignment},
    {1u, 0x3f800000u, 0x33c00001u, 0x3f7ffffeu, 0x3f7fffffu, e_disposition::alignment},
    {1u, 0x33c00001u, 0x3f800000u, 0xbf7ffffeu, 0xbf7fffffu, e_disposition::alignment},
    {1u, 0x3f800000u, 0x33400001u, 0x3f7fffffu, 0x3f800000u, e_disposition::alignment},
    {1u, 0x33400001u, 0x3f800000u, 0xbf7fffffu, 0xbf800000u, e_disposition::alignment},
    {1u, 0x3f800000u, 0x32c00001u, 0x3f7fffffu, 0x3f800000u, e_disposition::alignment},
    {1u, 0x32c00001u, 0x3f800000u, 0xbf7fffffu, 0xbf800000u, e_disposition::alignment},
    {1u, 0x3f800000u, 0x1fc00001u, 0x3f7fffffu, 0x3f800000u, e_disposition::alignment},
    {1u, 0x1fc00001u, 0x3f800000u, 0xbf7fffffu, 0xbf800000u, e_disposition::alignment},
    {1u, 0x3f800000u, 0x00c00001u, 0x3f7fffffu, 0x3f800000u, e_disposition::alignment},
    {1u, 0x00c00001u, 0x3f800000u, 0xbf7fffffu, 0xbf800000u, e_disposition::alignment},
}};

constexpr const s_difference* find_difference(unsigned operation, std::uint32_t a, std::uint32_t b)
{
    for (const auto& row : differences)
    {
        if (row.operation == operation && row.a == a && row.b == b)
        {
            return &row;
        }
    }
    return nullptr;
}

template<typename t_visit>
bool visit(t_visit visitor)
{
    for (const unsigned operation : {0u, 1u})
    {
        for (const auto& regs : cop1_raw_corpus::binary_layouts)
        {
            const auto word = 0x46000000u | (regs.ft << 16u) |
                (regs.fs << 11u) | (regs.fd << 6u) | operation;
            if (!visitor(operation, regs, word))
            {
                return false;
            }
        }
    }
    return true;
}
}
