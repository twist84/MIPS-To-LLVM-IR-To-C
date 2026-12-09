#pragma once

#include "cop1_acc_chain_corpus.h"

namespace cop1_flags_chain_corpus
{
using cop1_acc_chain_corpus::encode;
constexpr std::uint32_t transfer(unsigned format, unsigned rt)
{
    return 0x44000000u | (format << 21u) | (rt << 16u) | (31u << 11u);
}

struct s_step
{
    std::uint32_t word, clear_flags, set_flags;
    unsigned fpr;
    std::uint32_t bits;
};
constexpr unsigned no_fpr = 32u;
constexpr unsigned max_steps = 6u;
struct s_chain
{
    std::array<s_step, max_steps> steps;
};

// Fixed sources: f1=1, f2=2, f4=+FMAX, f5=min normal,
// f6=0.5, f7=-1, f8=0. FCR31 readbacks use distinct GPRs;
// writes to FCR31 use independent low32 GPR inputs.
inline constexpr std::array<std::uint32_t, 9> source_bits{
    0x3f800000u, 0x3f800000u, 0x40000000u, 0xdeadbeefu,
    0x7fffffffu, 0x00800000u, 0x3f000000u, 0xbf800000u, 0u
};

inline constexpr std::array<s_chain, 4> chains{{
    // O/SO set, condition replaced, O/U causes cleared but SO retained.
    {{{
        {encode(2, 4, 2, 3), 0xc000u, 0x8010u, 3u, 0x7fffffffu},
        {encode(0x34, 1, 2), 0x800000u, 0x800000u, no_fpr, 0u},
        {transfer(2, 9), 0u, 0u, no_fpr, 0u},
        {encode(0, 1, 2, 3), 0xc000u, 0u, 3u, 0x40400000u},
        {encode(0x30, 1, 2), 0x800000u, 0u, no_fpr, 0u},
        {transfer(2, 10), 0u, 0u, no_fpr, 0u},
    }}},
    // U/SU, D/SD, I/SI: each instruction replaces only its own causes.
    {{{
        {encode(2, 5, 6, 3), 0xc000u, 0x4008u, 3u, 0u},
        {encode(3, 1, 8, 3), 0x30000u, 0x10020u, 3u, 0x7fffffffu},
        {transfer(2, 9), 0u, 0u, no_fpr, 0u},
        {encode(4, 0, 7, 3), 0x30000u, 0x20040u, 3u, 0x3f800000u},
        {encode(0x32, 1, 1), 0x800000u, 0x800000u, no_fpr, 0u},
        {transfer(2, 10), 0u, 0u, no_fpr, 0u},
    }}},
    // CTC1 replaces all writable bits and forces readback constants.
    {{{
        {transfer(6, 11), 0xffffffffu, 0x0183c079u, no_fpr, 0u},
        {encode(0x30, 1, 2), 0x800000u, 0u, no_fpr, 0u},
        {transfer(2, 9), 0u, 0u, no_fpr, 0u},
        {transfer(6, 0), 0xffffffffu, 0x01000001u, no_fpr, 0u},
        {encode(0x36, 1, 2), 0x800000u, 0x800000u, no_fpr, 0u},
        {transfer(2, 10), 0u, 0u, no_fpr, 0u},
    }}},
    // Raw backing preservation until CTC1 explicitly normalizes it.
    {{{
        {encode(0x32, 1, 2), 0x800000u, 0u, no_fpr, 0u},
        {encode(0, 1, 2, 3), 0xc000u, 0u, 3u, 0x40400000u},
        {transfer(2, 9), 0u, 0u, no_fpr, 0u},
        {transfer(6, 12), 0xffffffffu, 0x01010021u, no_fpr, 0u},
        {encode(3, 1, 2, 3), 0x30000u, 0u, 3u, 0x3f000000u},
        {transfer(2, 10), 0u, 0u, no_fpr, 0u},
    }}},
}};
constexpr unsigned prefix_count = static_cast<unsigned>(chains.size()) * max_steps;
static_assert(prefix_count == 24u);
}
