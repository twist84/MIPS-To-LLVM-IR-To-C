#pragma once

#include "vu_transfer_corpus.h"

namespace vu_special_corpus
{
namespace reference = ee_reference;
using vu_transfer_corpus::s_registers;

struct s_case
{
    std::uint32_t lower, upper, initial_r, expected_r;
    std::string_view name;
    s_registers initial, expected;
    bool random, vu0_rnext_zero_destination;
};

constexpr std::uint32_t upper_nop = 0x000002ffu;
constexpr std::uint32_t lower_nop = 0x8000033cu;

template<typename t_visitor>
void visit(t_visitor&& run)
{
    constexpr std::array<std::uint32_t, 8> seeds{
        0u, 1u, 0x10u, 0x400000u, 0x400010u, 0x7fffffu, 0x555555u, 0x2aaaaau
    };
    constexpr std::array<std::string_view, 4> random_names{"rnext", "rget", "rinit", "rxor"};
    for (unsigned sample = 0u; sample < seeds.size(); ++sample)
    {
        const auto initial = vu_transfer_corpus::initial(
            {vu_transfer_corpus::e_transfer::move, 1u, 2u, 15u, sample});
        for (unsigned selector = 0u; selector < 4u; ++selector)
        {
            const bool reads_vf = selector >= 2u;
            for (const auto reg : {0u, 31u})
            {
                for (unsigned field = 0u; field < (reads_vf ? 4u : 16u); ++field)
                {
                    s_case item{0x8000043cu | selector | (field << 21u) |
                        (reads_vf ? reg << 11u : reg << 16u), upper_nop,
                        seeds[sample], seeds[sample], random_names[selector],
                        initial, initial, true, selector == 0u && reg == 0u};
                    if (selector == 0u)
                    {
                        item.expected_r = reference::specified_vu_rnext(item.initial_r);
                    }
                    else if (selector == 2u)
                    {
                        item.expected_r = reference::specified_vu_rinit(initial.vf[reg][field]);
                    }
                    else if (selector == 3u)
                    {
                        item.expected_r = reference::specified_vu_rxor(item.initial_r, initial.vf[reg][field]);
                    }
                    if (!reads_vf)
                    {
                        reference::s_vu_vector value{};
                        value.fill(reference::specified_vu_rget(item.expected_r));
                        item.expected.vf[reg] = reference::specified_vu_vector_write(
                            item.initial.vf[reg], value, field, reg);
                    }
                    run(item);
                }
            }
        }
    }

    constexpr std::array<unsigned, 4> fractions{0u, 4u, 12u, 15u};
    constexpr std::array<std::string_view, 4> itof_names{"itof0", "itof4", "itof12", "itof15"};
    constexpr std::array<std::string_view, 4> ftoi_names{"ftoi0", "ftoi4", "ftoi12", "ftoi15"};
    // Exactly representable integer inputs only; rounding-sensitive ITOF
    // operands belong to the next numerical discrepancy batch.
    constexpr std::array<reference::s_vu_vector, 2> integers{{
        {0u, 1u, 0xffffffffu, 0x80000000u},
        {0x007fffffu, 0xff800000u, 0x01000000u, 0x7fffff80u}
    }};
    constexpr std::array<reference::s_vu_vector, 2> floats{{
        {0u, 0x80000000u, 0x00000001u, 0x807fffffu},
        {0x3fc00000u, 0xbfc00000u, 0x4f000000u, 0xff800000u}
    }};
    struct s_layout { unsigned source, destination; };
    constexpr std::array<s_layout, 4> layouts{{{1u, 2u}, {1u, 1u}, {1u, 0u}, {0u, 2u}}};
    for (unsigned scale = 0u; scale < fractions.size(); ++scale)
    {
        for (unsigned direction = 0u; direction < 2u; ++direction)
        {
            for (const auto& regs : layouts)
            {
                for (unsigned sample = 0u; sample < 2u; ++sample)
                {
                    auto initial = vu_transfer_corpus::initial(
                        {vu_transfer_corpus::e_transfer::move, 1u, 2u, 15u, sample});
                    const bool to_float = direction == 0u;
                    if (regs.source != 0u)
                    {
                        initial.vf[regs.source] = to_float ? integers[sample] : floats[sample];
                    }
                    reference::s_vu_vector result{};
                    for (unsigned lane = 0u; lane < 4u; ++lane)
                    {
                        result[lane] = reference::evaluate_vu_fixed_candidate(
                            to_float, initial.vf[regs.source][lane], fractions[scale]).value();
                    }
                    for (unsigned mask = 0u; mask < 16u; ++mask)
                    {
                        s_case item{lower_nop, (to_float ? 0x13cu : 0x17cu) |
                            scale | (mask << 21u) | (regs.destination << 16u) |
                            (regs.source << 11u), 0x123456u, 0x123456u,
                            to_float ? itof_names[scale] : ftoi_names[scale],
                            initial, initial, false, false};
                        item.expected.vf[regs.destination] = reference::specified_vu_vector_write(
                            initial.vf[regs.destination], result, mask, regs.destination);
                        run(item);
                    }
                }
            }
        }
    }
}
}
