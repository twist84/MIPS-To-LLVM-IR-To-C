#include <ee_reference/reference.hpp>
#include "ee_vu0_micro_decode.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string_view>

namespace
{
namespace reference = ee_reference;
using op = ee::e_ee_vu0_micro_opcode;

// Explicit enum/name projection from the production declaration, not
// from the reference selector inventory. The raw enum is retained too.
constexpr std::string_view operation_name(op operation)
{
    switch (operation)
    {
    case op::UNKNOWN: return "";
    case op::LQ: return "lq";
    case op::SQ: return "sq";
    case op::ILW: return "ilw";
    case op::ISW: return "isw";
    case op::IADDIU: return "iaddiu";
    case op::ISUBIU: return "isubiu";
    case op::FCEQ: return "fceq";
    case op::FCSET: return "fcset";
    case op::FCAND: return "fcand";
    case op::FCOR: return "fcor";
    case op::FSEQ: return "fseq";
    case op::FSSET: return "fsset";
    case op::FSAND: return "fsand";
    case op::FSOR: return "fsor";
    case op::FMEQ: return "fmeq";
    case op::FMAND: return "fmand";
    case op::FMOR: return "fmor";
    case op::FCGET: return "fcget";
    case op::B: return "b";
    case op::BAL: return "bal";
    case op::JR: return "jr";
    case op::JALR: return "jalr";
    case op::IBEQ: return "ibeq";
    case op::IBNE: return "ibne";
    case op::IBLTZ: return "ibltz";
    case op::IBGTZ: return "ibgtz";
    case op::IBLEZ: return "iblez";
    case op::IBGEZ: return "ibgez";
    case op::IADD: return "iadd";
    case op::ISUB: return "isub";
    case op::IADDI: return "iaddi";
    case op::IAND: return "iand";
    case op::IOR: return "ior";
    case op::MOVE: return "move";
    case op::LQI: return "lqi";
    case op::DIV: return "div";
    case op::MTIR: return "mtir";
    case op::RNEXT: return "rnext";
    case op::MFP: return "mfp";
    case op::XTOP: return "xtop";
    case op::XGKICK: return "xgkick";
    case op::ESADD: return "esadd";
    case op::EATAN_XY: return "eatanxy";
    case op::ESQRT: return "esqrt";
    case op::ESIN: return "esin";
    case op::MR32: return "mr32";
    case op::SQI: return "sqi";
    case op::SQRT: return "sqrt";
    case op::MFIR: return "mfir";
    case op::RGET: return "rget";
    case op::XITOP: return "xitop";
    case op::ERSADD: return "ersadd";
    case op::EATAN_XZ: return "eatanxz";
    case op::ERSQRT: return "ersqrt";
    case op::EATAN: return "eatan";
    case op::LQD: return "lqd";
    case op::RSQRT: return "rsqrt";
    case op::ILWR: return "ilwr";
    case op::RINIT: return "rinit";
    case op::ELENG: return "eleng";
    case op::ESUM: return "esum";
    case op::ERCPR: return "ercpr";
    case op::EEXP: return "eexp";
    case op::SQD: return "sqd";
    case op::WAITQ: return "waitq";
    case op::ISWR: return "iswr";
    case op::RXOR: return "rxor";
    case op::ERLENG: return "erleng";
    case op::WAITP: return "waitp";
    case op::ADD_X: return "addx";
    case op::ADD_Y: return "addy";
    case op::ADD_Z: return "addz";
    case op::ADD_W: return "addw";
    case op::SUB_X: return "subx";
    case op::SUB_Y: return "suby";
    case op::SUB_Z: return "subz";
    case op::SUB_W: return "subw";
    case op::MADD_X: return "maddx";
    case op::MADD_Y: return "maddy";
    case op::MADD_Z: return "maddz";
    case op::MADD_W: return "maddw";
    case op::MSUB_X: return "msubx";
    case op::MSUB_Y: return "msuby";
    case op::MSUB_Z: return "msubz";
    case op::MSUB_W: return "msubw";
    case op::MAX_X: return "maxx";
    case op::MAX_Y: return "maxy";
    case op::MAX_Z: return "maxz";
    case op::MAX_W: return "maxw";
    case op::MINI_X: return "minix";
    case op::MINI_Y: return "miniy";
    case op::MINI_Z: return "miniz";
    case op::MINI_W: return "miniw";
    case op::MUL_X: return "mulx";
    case op::MUL_Y: return "muly";
    case op::MUL_Z: return "mulz";
    case op::MUL_W: return "mulw";
    case op::MUL_Q: return "mulq";
    case op::MAX_I: return "maxi";
    case op::MUL_I: return "muli";
    case op::MINI_I: return "minii";
    case op::ADD_Q: return "addq";
    case op::MADD_Q: return "maddq";
    case op::ADD_I: return "addi";
    case op::MADD_I: return "maddi";
    case op::SUB_Q: return "subq";
    case op::MSUB_Q: return "msubq";
    case op::SUB_I: return "subi";
    case op::MSUB_I: return "msubi";
    case op::ADD: return "add";
    case op::MADD: return "madd";
    case op::MUL: return "mul";
    case op::MAX: return "max";
    case op::SUB: return "sub";
    case op::MSUB: return "msub";
    case op::OPMSUB: return "opmsub";
    case op::MINI: return "mini";
    case op::ADDA_X: return "addax";
    case op::SUBA_X: return "subax";
    case op::MADDA_X: return "maddax";
    case op::MSUBA_X: return "msubax";
    case op::ITOF0: return "itof0";
    case op::FTOI0: return "ftoi0";
    case op::MULA_X: return "mulax";
    case op::MULA_Q: return "mulaq";
    case op::ADDA_Q: return "addaq";
    case op::SUBA_Q: return "subaq";
    case op::ADDA: return "adda";
    case op::SUBA: return "suba";
    case op::ADDA_Y: return "adday";
    case op::SUBA_Y: return "subay";
    case op::MADDA_Y: return "madday";
    case op::MSUBA_Y: return "msubay";
    case op::ITOF4: return "itof4";
    case op::FTOI4: return "ftoi4";
    case op::MULA_Y: return "mulay";
    case op::ABS: return "abs";
    case op::MADDA_Q: return "maddaq";
    case op::MSUBA_Q: return "msubaq";
    case op::MADDA: return "madda";
    case op::MSUBA: return "msuba";
    case op::ADDA_Z: return "addaz";
    case op::SUBA_Z: return "subaz";
    case op::MADDA_Z: return "maddaz";
    case op::MSUBA_Z: return "msubaz";
    case op::ITOF12: return "itof12";
    case op::FTOI12: return "ftoi12";
    case op::MULA_Z: return "mulaz";
    case op::MULA_I: return "mulai";
    case op::ADDA_I: return "addai";
    case op::SUBA_I: return "subai";
    case op::MULA: return "mula";
    case op::OPMULA: return "opmula";
    case op::ADDA_W: return "addaw";
    case op::SUBA_W: return "subaw";
    case op::MADDA_W: return "maddaw";
    case op::MSUBA_W: return "msubaw";
    case op::ITOF15: return "itof15";
    case op::FTOI15: return "ftoi15";
    case op::MULA_W: return "mulaw";
    case op::CLIP: return "clip";
    case op::MADDA_I: return "maddai";
    case op::MSUBA_I: return "msubai";
    case op::NOP: return "nop";
    }
    return {};
}

bool fields_equal(const ee::s_ee_vu0_micro_op_fields& fields,
                  std::uint32_t word, bool upper)
{
    const auto ft = reference::extract_bits(word, {16, 5});
    const auto fs = reference::extract_bits(word, {11, 5});
    const auto fd = reference::extract_bits(word, {6, 5});
    return fields.m_opcode == (upper ? reference::extract_bits(word, {0, 6})
                                     : reference::extract_bits(word, {25, 7})) &&
           fields.m_ft == ft && fields.m_fs == fs && fields.m_fd == fd &&
           fields.m_it == (ft & 15u) && fields.m_is == (fs & 15u) &&
           fields.m_id == (fd & 15u) &&
           fields.m_xyzw == reference::extract_bits(word, {21, 4});
}

std::set<std::uint32_t> samples(bool upper)
{
    std::set<std::uint32_t> result;
    constexpr std::array<std::uint32_t, 5> patterns{
        0u, 0xffffffffu, 0x55555555u, 0xaaaaaaaau, 0x01234567u
    };
    const auto domain = upper ? reference::e_domain::vu_upper : reference::e_domain::vu_lower;
    for (const auto& leaf : reference::all_instructions())
    {
        if (leaf.domain == domain)
        {
            for (const auto pattern : patterns)
            {
                result.insert(leaf.value | (pattern & ~leaf.mask));
            }
        }
    }
    // Sweep every low selector, including secondary/reserved slots.
    for (std::uint32_t low = 0; low < 2048u; ++low)
    {
        for (const auto pattern : patterns)
        {
            result.insert((upper ? 0u : 0x80000000u) | low |
                          (pattern & (upper ? 0xfffff800u : 0x01fff800u)));
        }
    }
    if (!upper)
    {
        for (std::uint32_t primary = 0; primary < 128u; ++primary)
        {
            for (const auto pattern : patterns)
            {
                result.insert((primary << 25) | (pattern & 0x01ffffffu));
            }
        }
    }
    return result;
}

bool compare_domain(std::ostream& report, bool upper)
{
    const auto domain = upper ? reference::e_domain::vu_upper : reference::e_domain::vu_lower;
    const auto words = samples(upper);
    std::map<std::string_view, std::size_t> counts;
    std::size_t field_mismatches = 0;
    for (const auto word : words)
    {
        const auto expected = reference::decode(domain, word);
        const auto actual = ee::decode_micro_op_fields(word, upper);
        const auto name = operation_name(actual.m_operation);
        const bool fields = fields_equal(actual, word, upper);
        field_mismatches += fields ? 0u : 1u;
        std::string_view observation = "name_difference";
        if (expected.instruction == nullptr)
        {
            observation = actual.m_operation == op::UNKNOWN ? "both_unknown" : "production_only";
        }
        else if (actual.m_operation == op::UNKNOWN)
        {
            observation = "reference_only";
        }
        else if (expected.instruction->name == name)
        {
            observation = "name_agrees";
        }
        ++counts[observation];
        report << (upper ? "upper" : "lower") << '\t' << std::hex << word << std::dec << '\t'
               << (expected.instruction != nullptr ? expected.instruction->identity : std::string_view{}) << '\t'
               << (expected.instruction != nullptr ? expected.instruction->name : std::string_view{}) << '\t'
               << static_cast<unsigned>(actual.m_operation) << '\t' << name << '\t'
               << observation << '\t' << fields << '\n';
    }
    std::cout << (upper ? "VU upper" : "VU lower") << " unique_words=" << words.size()
              << " raw_field_mismatches=" << field_mismatches << '\n';
    for (const auto& [key, count] : counts)
    {
        std::cout << key << ": " << count << '\n';
    }
    // The accepted pinned sample has only name agreement or both unknown.
    // Newly observed disagreements require review, not automatic repair.
    const auto disagreements = counts["name_difference"] +
                               counts["reference_only"] + counts["production_only"];
    std::cout << "VU decoder regression observations=" << disagreements << '\n';
    return !words.empty() && field_mismatches == 0 && disagreements == 0;
}

// This tests the actual private little-endian word reader. Pair literal
// gating and normalized runtime flags are outside this isolated decoder.
bool check_word_reader()
{
    constexpr std::array<std::uint8_t, 8> bytes{0x67, 0x45, 0x23, 0x01, 0xef, 0xcd, 0xab, 0x89};
    return ee::read_le32(bytes.data()) == 0x01234567u &&
           ee::read_le32(bytes.data() + 4) == 0x89abcdefu;
}
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 2;
    }
    std::ofstream report(argv[1], std::ios::binary | std::ios::trunc);
    if (!report)
    {
        return 2;
    }
    report << "half\tword_hex\treference_identity\treference_name\tproduction_enum\tproduction_name\tobservation\tfields_equal\n";
    const bool upper = compare_domain(report, true);
    const bool lower = compare_domain(report, false);
    report.flush();
    return upper && lower && check_word_reader() && report.good() ? 0 : 1;
}
