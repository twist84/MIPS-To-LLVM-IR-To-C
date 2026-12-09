#pragma once

#include <array>
#include <cstdint>

namespace cop1_acc_chain_corpus
{
constexpr unsigned acc_destination = 32u;
constexpr unsigned no_destination = 33u;
constexpr unsigned max_steps = 5u;

constexpr std::uint32_t encode(unsigned funct, unsigned fs, unsigned ft, unsigned fd = 0u)
{
    return 0x46000000u | (ft << 16u) | (fs << 11u) | (fd << 6u) | funct;
}

struct s_step
{
    std::uint32_t word;
    unsigned destination;
    std::uint32_t bits, cause, product_sticky;
};

struct s_chain
{
    std::uint32_t acc, latch;
    unsigned length;
    std::array<s_step, max_steps> steps;
};

// FPR0..7 are seeded with 1, 1, 2, an unrelated value, +FMAX,
// minimum normal, 0.5, -1. All other backing slots are independent.
// Exact simple arithmetic and accepted MAC boundary cases; no new
// numerical difference is silently absorbed by these chain tests.
inline constexpr std::array<std::uint32_t, 8> source_bits{
    0x3f800000u, 0x3f800000u, 0x40000000u, 0xdeadbeefu,
    0x7fffffffu, 0x00800000u, 0x3f000000u, 0xbf800000u
};

inline constexpr std::array<s_chain, 6> chains{{
    // ACC -> ACC -> FPR -> ACC, consuming the newly written FPR.
    {0u, 0u, 4u, {{
        {encode(0x1a, 1, 2), acc_destination, 0x40000000u, 0u, 0u},
        {encode(0x1e, 1, 1), acc_destination, 0x40400000u, 0u, 0u},
        {encode(0x1c, 1, 1, 3), 3u, 0x40800000u, 0u, 0u},
        {encode(0x1f, 3, 1), acc_destination, 0xbf800000u, 0u, 0u},
    }}},
    // Overflow, FPR-only observation, opposite product priority,
    // then primitive overwrite clears the overflow latch.
    {0x7fffffffu, 0u, 4u, {{
        {encode(0x1a, 4, 2), acc_destination, 0x7fffffffu, 0x8000u, 0u},
        {encode(0x1c, 1, 1, 3), 3u, 0x7fffffffu, 0x8000u, 0u},
        {encode(0x1f, 4, 2), acc_destination, 0xffffffffu, 0x8000u, 0u},
        {encode(0x18, 1, 1), acc_destination, 0x40000000u, 0u, 0u},
    }}},
    // Incoming saturated negative ACC, intermediate product SU,
    // cancellation/reset, then sticky preservation on ordinary MAC.
    {0xffffffffu, 1u, 4u, {{
        {encode(0x1c, 1, 1, 3), 3u, 0xffffffffu, 0x8000u, 0u},
        {encode(0x1e, 5, 6), acc_destination, 0xffffffffu, 0x8000u, 8u},
        {encode(0x19, 1, 1), acc_destination, 0u, 0u, 0u},
        {encode(0x1c, 1, 1, 3), 3u, 0x3f800000u, 0u, 0u},
    }}},
    // Finite maximum with clear latch must cancel, not saturate.
    {0x7fffffffu, 0u, 4u, {{
        {encode(0x1d, 4, 1, 3), 3u, 0u, 0u, 0u},
        {encode(0x1e, 3, 1), acc_destination, 0x7fffffffu, 0u, 0u},
        {encode(0x1a, 4, 1), acc_destination, 0x7fffffffu, 0u, 0u},
        {encode(0x1f, 4, 1), acc_destination, 0u, 0u, 0u},
    }}},
    // Non-COP1 NOP invalidates the emitter's write-through cache.
    // The following MAC must reload the committed ACC and FPR state.
    {0x3f800000u, 0u, 5u, {{
        {encode(0x1a, 1, 2), acc_destination, 0x40000000u, 0u, 0u},
        {encode(0x1c, 1, 1, 3), 3u, 0x40400000u, 0u, 0u},
        {0u, no_destination, 0u, 0u, 0u},
        {encode(0x1e, 3, 1), acc_destination, 0x40a00000u, 0u, 0u},
        {encode(0x1d, 1, 2, 3), 3u, 0x40400000u, 0u, 0u},
    }}},
    // FPR0 is an ordinary register and an overlapping source/dest.
    {0x3f800000u, 0u, 4u, {{
        {encode(0x1a, 0, 2), acc_destination, 0x40000000u, 0u, 0u},
        {encode(0x1c, 1, 1, 0), 0u, 0x40400000u, 0u, 0u},
        {encode(0x1e, 0, 2), acc_destination, 0x41000000u, 0u, 0u},
        {encode(0x1d, 0, 1, 0), 0u, 0x40a00000u, 0u, 0u},
    }}},
}};

constexpr unsigned prefix_count()
{
    unsigned count = 0u;
    for (const auto& chain : chains)
    {
        count += chain.length;
    }
    return count;
}
static_assert(prefix_count() == 25u);
}
