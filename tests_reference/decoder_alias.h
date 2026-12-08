#pragma once

#include <ee_reference/reference.hpp>
#include "decoder_identity.h"

namespace decoder_alias
{
struct s_alias
{
    std::string_view reference_name;
    std::string_view production_name;
    std::uint32_t mask;
    std::uint32_t value;
};

// Explicit, encoding-scoped spelling differences observed in the hosted
// inventory. Never normalize arbitrary names or discard interlock bits.
inline constexpr s_alias aliases[] = {
    {"add_s", "add.s", 0xffe0003fu, 0x46000000u},
    {"sub_s", "sub.s", 0xffe0003fu, 0x46000001u},
    {"mul_s", "mul.s", 0xffe0003fu, 0x46000002u},
    {"div_s", "div.s", 0xffe0003fu, 0x46000003u},
    {"sqrt_s", "sqrt.s", 0xffe0003fu, 0x46000004u},
    {"abs_s", "abs.s", 0xffe0003fu, 0x46000005u},
    {"mov_s", "mov.s", 0xffe0003fu, 0x46000006u},
    {"neg_s", "neg.s", 0xffe0003fu, 0x46000007u},
    {"rsqrt_s", "rsqrt.s", 0xffe0003fu, 0x46000016u},
    {"adda_s", "adda.s", 0xffe0003fu, 0x46000018u},
    {"suba_s", "suba.s", 0xffe0003fu, 0x46000019u},
    {"mula_s", "mula.s", 0xffe0003fu, 0x4600001au},
    {"madd_s", "madd.s", 0xffe0003fu, 0x4600001cu},
    {"msub_s", "msub.s", 0xffe0003fu, 0x4600001du},
    {"madda_s", "madda.s", 0xffe0003fu, 0x4600001eu},
    {"msuba_s", "msuba.s", 0xffe0003fu, 0x4600001fu},
    {"cvt_w", "cvt.w.s", 0xffe0003fu, 0x46000024u},
    {"max_s", "max.s", 0xffe0003fu, 0x46000028u},
    {"min_s", "min.s", 0xffe0003fu, 0x46000029u},
    {"c_f", "c.f.s", 0xffe0003fu, 0x46000030u},
    {"c_eq", "c.eq.s", 0xffe0003fu, 0x46000032u},
    {"c_lt", "c.lt.s", 0xffe0003fu, 0x46000034u},
    {"c_le", "c.le.s", 0xffe0003fu, 0x46000036u},
    {"cvt_s", "cvt_s_w", 0xffe0003fu, 0x46800020u},
    {"qmfc2", "qmfc2.i", 0xffe007ffu, 0x48200001u},
    {"cfc2", "cfc2.i", 0xffe007ffu, 0x48400001u},
    {"qmtc2", "qmtc2.i", 0xffe007ffu, 0x48a00001u},
    {"ctc2", "ctc2.i", 0xffe007ffu, 0x48c00001u},
};

constexpr bool matches(std::string_view reference_name, std::string_view production_name,
                       std::uint32_t word)
{
    bool result = false;
    for (const auto& alias : aliases)
    {
        if (alias.reference_name == reference_name &&
            alias.production_name == production_name &&
            (word & alias.mask) == alias.value)
        {
            result = true;
            break;
        }
    }
    return result;
}

inline bool check_aliases()
{
    bool passed = true;
    for (const auto& alias : aliases)
    {
        const auto expected = ee_reference::decode_ee(alias.value);
        const auto actual = ee::decode(0x00100000u, alias.value);
        const auto grouped = decoder_identity::grouped_name(actual);
        const std::string_view name = grouped.empty() ? std::string_view(actual.mnemonic) : grouped;
        passed = passed && expected.instruction != nullptr &&
                 actual.valid != ee::e_ee_valid::INVALID &&
                 expected.instruction->name == alias.reference_name &&
                 name == alias.production_name &&
                 matches(alias.reference_name, name, alias.value) &&
                 !matches(alias.reference_name, name, alias.value ^ 0x80000000u);
    }
    return passed;
}
}
