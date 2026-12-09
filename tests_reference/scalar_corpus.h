#pragma once

#include <array>
#include <cstdint>

namespace scalar_corpus
{
constexpr std::uint32_t entry_pc = 0x1000u;
constexpr std::array<std::uint32_t, 10> selectors{0x21u, 0x23u, 0x2du, 0x2fu,
    0x24u, 0x25u, 0x26u, 0x27u, 0x2au, 0x2bu};
constexpr std::array<std::uint64_t, 16> edges{
    0u, 1u, 2u, 0x7fffffffu, 0x80000000u, 0x80000001u, 0xffffffffu,
    0x100000000ULL, 0xffffffff00000000ULL, 0xffffffff7fffffffULL,
    0xffffffff80000000ULL, 0x7fffffffffffffffULL, 0x8000000000000000ULL,
    0x8000000000000001ULL, 0xfffffffffffffffeULL, 0xffffffffffffffffULL};
struct s_registers
{
    unsigned rs, rt, rd;
};
constexpr std::array<s_registers, 12> layouts{{{1,2,3}, {1,2,1}, {1,2,2},
    {1,1,3}, {1,1,1}, {0,2,3}, {1,0,3}, {0,0,3}, {1,2,0},
    {0,2,0}, {1,0,0}, {0,0,0}}};
}
