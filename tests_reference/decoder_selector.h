#pragma once

#include "ee_decoder.h"

#include <cstdint>
#include <optional>

namespace decoder_selector
{
struct s_selector
{
    std::uint32_t mask;
    std::uint32_t value;

    constexpr bool operator==(const s_selector&) const = default;
};

// Coordinate projection of the actual decoder's non-invalid MMI/COP2
// results. Does not infer instruction names or architectural support.
constexpr std::optional<s_selector> production_selector(const ee::s_ee_instruction& actual)
{
    std::optional<s_selector> result;
    if (actual.valid != ee::e_ee_valid::INVALID)
    {
        if (actual.opcode == ee::e_ee_opcode::OP_MMI)
        {
            const auto funct = actual.funct;
            const bool nested = funct == 0x08u || funct == 0x09u ||
                                funct == 0x28u || funct == 0x29u;
            const std::uint32_t mask = nested ? 0xfc0007ffu : 0xfc00003fu;
            result = s_selector{mask, actual.opcode_word & mask};
        }
        else if (actual.opcode == ee::e_ee_opcode::OP_COP2)
        {
            std::uint32_t mask = 0;
            if (actual.rs >= 0x10u)
            {
                mask = actual.funct >= 0x3cu ? 0xfe0007ffu : 0xfe00003fu;
            }
            else if (actual.rs == 1u || actual.rs == 2u ||
                     actual.rs == 5u || actual.rs == 6u)
            {
                // The interlock bit is an operand variant, not a selector.
                mask = 0xffe00000u;
            }
            else if (actual.rs == 8u && actual.rt <= 3u)
            {
                mask = 0xffff0000u;
            }
            if (mask != 0)
            {
                result = s_selector{mask, actual.opcode_word & mask};
            }
        }
    }
    return result;
}

inline bool check_production_selectors()
{
    constexpr std::uint32_t pc = 0x00100000u;
    return production_selector(ee::decode(pc, 0x70000000u)) ==
               s_selector{0xfc00003fu, 0x70000000u} &&
           production_selector(ee::decode(pc, 0x70000008u)) ==
               s_selector{0xfc0007ffu, 0x70000008u} &&
           !production_selector(ee::decode(pc, 0x700002c8u)).has_value() &&
           production_selector(ee::decode(pc, 0x4a000000u)) ==
               s_selector{0xfe00003fu, 0x4a000000u} &&
           production_selector(ee::decode(pc, 0x4a00003cu)) ==
               s_selector{0xfe0007ffu, 0x4a00003cu} &&
           !production_selector(ee::decode(pc, 0x4a0002bfu)).has_value() &&
           production_selector(ee::decode(pc, 0x48200000u)) ==
               s_selector{0xffe00000u, 0x48200000u} &&
           production_selector(ee::decode(pc, 0x48200001u)) ==
               s_selector{0xffe00000u, 0x48200000u} &&
           !production_selector(ee::decode(pc, 0x48200002u)).has_value() &&
           production_selector(ee::decode(pc, 0x49030000u)) ==
               s_selector{0xffff0000u, 0x49030000u} &&
           !production_selector(ee::decode(pc, 0x49040000u)).has_value();
}
}
