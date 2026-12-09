#pragma once

#include "ee_decoder.h"

#include <cstdint>
#include <string_view>

namespace decoder_identity
{
// Test-only projection of grouped diagnostic names in the pinned production
// decoder. This does not establish architectural legality or execution support.
struct s_grouped_identity
{
    std::string_view group;
    std::uint32_t mask;
    std::uint32_t value;
    std::string_view name;
    std::uint32_t example;
};

inline constexpr s_grouped_identity grouped_identities[] = {
    {"shift", 0xfc00003fu, 0x00000000u, "sll", 0x00000000u},
    {"shift", 0xfc00003fu, 0x00000002u, "srl", 0x00000002u},
    {"shift", 0xfc00003fu, 0x00000003u, "sra", 0x00000003u},
    {"shift", 0xfc00003fu, 0x00000004u, "sllv", 0x00000004u},
    {"shift", 0xfc00003fu, 0x00000006u, "srlv", 0x00000006u},
    {"shift", 0xfc00003fu, 0x00000007u, "srav", 0x00000007u},
    {"shift", 0xfc00003fu, 0x00000014u, "dsllv", 0x00000014u},
    {"shift", 0xfc00003fu, 0x00000016u, "dsrlv", 0x00000016u},
    {"shift", 0xfc00003fu, 0x00000017u, "dsrav", 0x00000017u},
    {"shift", 0xfc00003fu, 0x00000038u, "dsll", 0x00000038u},
    {"shift", 0xfc00003fu, 0x0000003au, "dsrl", 0x0000003au},
    {"shift", 0xfc00003fu, 0x0000003bu, "dsra", 0x0000003bu},
    {"shift", 0xfc00003fu, 0x0000003cu, "dsll32", 0x0000003cu},
    {"shift", 0xfc00003fu, 0x0000003eu, "dsrl32", 0x0000003eu},
    {"shift", 0xfc00003fu, 0x0000003fu, "dsra32", 0x0000003fu},
    {"hilo", 0xfc00003fu, 0x00000010u, "mfhi", 0x00000010u},
    {"hilo", 0xfc00003fu, 0x00000011u, "mthi", 0x00000011u},
    {"hilo", 0xfc00003fu, 0x00000012u, "mflo", 0x00000012u},
    {"hilo", 0xfc00003fu, 0x00000013u, "mtlo", 0x00000013u},
    {"hilo", 0xfc00003fu, 0x00000018u, "mult", 0x00000018u},
    {"hilo", 0xfc00003fu, 0x00000019u, "multu", 0x00000019u},
    {"hilo", 0xfc00003fu, 0x0000001au, "div", 0x0000001au},
    {"hilo", 0xfc00003fu, 0x0000001bu, "divu", 0x0000001bu},
    {"signed_arith", 0xfc00003fu, 0x00000020u, "add", 0x00000020u},
    {"signed_arith", 0xfc00003fu, 0x00000022u, "sub", 0x00000022u},
    {"signed_arith", 0xfc00003fu, 0x0000002cu, "dadd", 0x0000002cu},
    {"signed_arith", 0xfc00003fu, 0x0000002eu, "dsub", 0x0000002eu},
    {"r_arith", 0xfc00003fu, 0x00000021u, "addu", 0x00000021u},
    {"r_arith", 0xfc00003fu, 0x00000023u, "subu", 0x00000023u},
    {"r_arith", 0xfc00003fu, 0x00000024u, "and", 0x00000024u},
    {"r_arith", 0xfc00003fu, 0x00000025u, "or", 0x00000025u},
    {"r_arith", 0xfc00003fu, 0x00000026u, "xor", 0x00000026u},
    {"r_arith", 0xfc00003fu, 0x00000027u, "nor", 0x00000027u},
    {"r_arith", 0xfc00003fu, 0x0000002du, "daddu", 0x0000002du},
    {"r_arith", 0xfc00003fu, 0x0000002fu, "dsubu", 0x0000002fu},
    {"movc", 0xfc00003fu, 0x0000000au, "movz", 0x0000000au},
    {"movc", 0xfc00003fu, 0x0000000bu, "movn", 0x0000000bu},
    {"trap", 0xfc00003fu, 0x00000030u, "tge", 0x00000030u},
    {"trap", 0xfc00003fu, 0x00000031u, "tgeu", 0x00000031u},
    {"trap", 0xfc00003fu, 0x00000032u, "tlt", 0x00000032u},
    {"trap", 0xfc00003fu, 0x00000033u, "tltu", 0x00000033u},
    {"trap", 0xfc00003fu, 0x00000034u, "teq", 0x00000034u},
    {"trap", 0xfc00003fu, 0x00000036u, "tne", 0x00000036u},
    {"regimm_trap", 0xfc1f0000u, 0x04080000u, "tgei", 0x04080000u},
    {"regimm_trap", 0xfc1f0000u, 0x04090000u, "tgeiu", 0x04090000u},
    {"regimm_trap", 0xfc1f0000u, 0x040a0000u, "tlti", 0x040a0000u},
    {"regimm_trap", 0xfc1f0000u, 0x040b0000u, "tltiu", 0x040b0000u},
    {"regimm_trap", 0xfc1f0000u, 0x040c0000u, "teqi", 0x040c0000u},
    {"regimm_trap", 0xfc1f0000u, 0x040e0000u, "tnei", 0x040e0000u},
    {"bc0", 0xffff0000u, 0x41000000u, "bc0f", 0x41000000u},
    {"bc0", 0xffff0000u, 0x41010000u, "bc0t", 0x41010000u},
    {"bc0", 0xffff0000u, 0x41020000u, "bc0fl", 0x41020000u},
    {"bc0", 0xffff0000u, 0x41030000u, "bc0tl", 0x41030000u},
    {"bc1", 0xffff0000u, 0x45000000u, "bc1f", 0x45000000u},
    {"bc1", 0xffff0000u, 0x45010000u, "bc1t", 0x45010000u},
    {"bc1", 0xffff0000u, 0x45020000u, "bc1fl", 0x45020000u},
    {"bc1", 0xffff0000u, 0x45030000u, "bc1tl", 0x45030000u},
    {"tlb", 0xffe0003fu, 0x42000001u, "tlbr", 0x42000001u},
    {"tlb", 0xffe0003fu, 0x42000002u, "tlbwi", 0x42000002u},
    {"tlb", 0xffe0003fu, 0x42000006u, "tlbwr", 0x42000006u},
    {"tlb", 0xffe0003fu, 0x42000008u, "tlbp", 0x42000008u},
    {"cop1_transfer", 0xffe00000u, 0x44000000u, "mfc1", 0x44000000u},
    {"cop1_transfer", 0xffe00000u, 0x44800000u, "mtc1", 0x44800000u},
    {"cop1_fcsr", 0xffe00000u, 0x44400000u, "cfc1", 0x4440f800u},
    {"cop1_fcsr", 0xffe00000u, 0x44c00000u, "ctc1", 0x44c0f800u},
    {"cop1_control", 0xffe00000u, 0x44400000u, "cfc1", 0x44400000u},
    {"cop1_control", 0xffe00000u, 0x44c00000u, "ctc1", 0x44c00000u},
    {"cop1_s", 0xffe0003fu, 0x46000000u, "add.s", 0x46000000u},
    {"cop1_s", 0xffe0003fu, 0x46000001u, "sub.s", 0x46000001u},
    {"cop1_s", 0xffe0003fu, 0x46000002u, "mul.s", 0x46000002u},
    {"cop1_s", 0xffe0003fu, 0x46000003u, "div.s", 0x46000003u},
    {"cop1_s", 0xffe0003fu, 0x46000004u, "sqrt.s", 0x46000004u},
    {"cop1_s", 0xffe0003fu, 0x46000005u, "abs.s", 0x46000005u},
    {"cop1_s", 0xffe0003fu, 0x46000006u, "mov.s", 0x46000006u},
    {"cop1_s", 0xffe0003fu, 0x46000007u, "neg.s", 0x46000007u},
    {"cop1_s", 0xffe0003fu, 0x46000016u, "rsqrt.s", 0x46000016u},
    {"cop1_s", 0xffe0003fu, 0x46000018u, "adda.s", 0x46000018u},
    {"cop1_s", 0xffe0003fu, 0x46000019u, "suba.s", 0x46000019u},
    {"cop1_s", 0xffe0003fu, 0x4600001au, "mula.s", 0x4600001au},
    {"cop1_s", 0xffe0003fu, 0x4600001cu, "madd.s", 0x4600001cu},
    {"cop1_s", 0xffe0003fu, 0x4600001du, "msub.s", 0x4600001du},
    {"cop1_s", 0xffe0003fu, 0x4600001eu, "madda.s", 0x4600001eu},
    {"cop1_s", 0xffe0003fu, 0x4600001fu, "msuba.s", 0x4600001fu},
    {"cop1_s", 0xffe0003fu, 0x46000024u, "cvt.w.s", 0x46000024u},
    {"cop1_s", 0xffe0003fu, 0x46000028u, "max.s", 0x46000028u},
    {"cop1_s", 0xffe0003fu, 0x46000029u, "min.s", 0x46000029u},
    {"cop1_s", 0xffe0003fu, 0x46000030u, "c.f.s", 0x46000030u},
    {"cop1_s", 0xffe0003fu, 0x46000032u, "c.eq.s", 0x46000032u},
    {"cop1_s", 0xffe0003fu, 0x46000034u, "c.lt.s", 0x46000034u},
    {"cop1_s", 0xffe0003fu, 0x46000036u, "c.le.s", 0x46000036u},
};

constexpr std::string_view grouped_name(const ee::s_ee_instruction& actual)
{
    std::string_view result;
    if (actual.valid != ee::e_ee_valid::INVALID)
    {
        for (const auto& entry : grouped_identities)
        {
            if (entry.group == actual.mnemonic &&
                (actual.opcode_word & entry.mask) == entry.value)
            {
                result = entry.name;
                break;
            }
        }
    }
    return result;
}

inline bool check_grouped_identities()
{
    bool passed = true;
    for (const auto& entry : grouped_identities)
    {
        auto actual = ee::decode(0x00100000u, entry.example);
        passed = passed && entry.group == actual.mnemonic &&
                 grouped_name(actual) == entry.name;
        actual.valid = ee::e_ee_valid::INVALID;
        passed = passed && grouped_name(actual).empty();
    }
    return passed;
}
}
