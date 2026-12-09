#pragma once

#include "vu_fmac_corpus.h"
#include <ee_reference/vu_observed_fp.hpp>

namespace vu_fmac_observed_corpus
{
namespace reference = ee_reference;
using vu_fmac_corpus::op;
using vu_fmac_corpus::operand;
using vu_fmac_corpus::s_case;

template<typename t_visitor>
void visit(t_visitor&& run)
{
    struct s_operation
    {
        op operation;
        unsigned selector;
        std::string_view name;
    };
    constexpr std::array<s_operation, 3> operations{{
        {op::add, 0x28u, "add"}, {op::sub, 0x2cu, "sub"}, {op::mul, 0x2au, "mul"}
    }};
    constexpr std::array<std::uint32_t, 16> words{
        0u, 0x80000000u, 1u, 0x807fffffu,
        0x00800000u, 0x00800001u, 0x80800001u, 0x3f000001u,
        0x3f7ffffeu, 0x3f800001u, 0xbf800000u, 0x42546665u,
        0x7f7fffffu, 0x7f800000u, 0x7fffffffu, 0xffffffffu
    };
    constexpr reference::s_vu_vector acc{0x40000000u, 0xc0000000u, 0x40800000u, 0xc0800000u};
    // Ordered Cartesian product; swapping Fs/Ft is not a valid
    // multiplier optimisation. Rotate the snapshots to exercise all lanes.
    for (const auto& operation : operations)
    {
        for (unsigned a = 0u; a < words.size(); ++a)
        {
            for (unsigned b = 0u; b < words.size(); ++b)
            {
                auto initial = vu_transfer_corpus::initial(
                    {vu_transfer_corpus::e_transfer::move, 1u, 2u, 15u, 0u});
                for (unsigned lane = 0u; lane < 4u; ++lane)
                {
                    initial.vf[1][lane] = words[(a + lane) % words.size()];
                    initial.vf[2][lane] = words[(b + 3u * lane) % words.size()];
                }
                for (const auto mask : {0u, 1u, 5u, 10u, 14u, 15u})
                {
                    s_case item{operation.selector | (3u << 6u) | (1u << 11u) |
                        (2u << 16u) | (mask << 21u), operation.name, initial, initial, acc};
                    reference::s_vu_vector observed{};
                    for (unsigned lane = 0u; lane < 4u; ++lane)
                    {
                        const auto x = initial.vf[1][lane];
                        const auto y = initial.vf[2][lane];
                        observed[lane] = operation.operation == op::mul ?
                            reference::vu_observed_fp::multiply(x, y) :
                            reference::vu_observed_fp::add(x,
                                y ^ (operation.operation == op::sub ? 0x80000000u : 0u));
                    }
                    item.expected.vf[3] = reference::specified_vu_vector_write(
                        initial.vf[3], observed, mask, 3u);
                    const auto mathematical = reference::evaluate_vu_vector_candidate(
                        operation.operation, operand::vector, initial.vf[1], initial.vf[2],
                        0u, acc, initial.vf[3], mask, 3u, 0u, 0u).value().value;
                    run(item, mathematical, mask);
                }
            }
        }
    }
}
}
