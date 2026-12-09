#pragma once

#include "vu_acc_corpus.h"

namespace vu_scalar_fmac_corpus
{
namespace reference = ee_reference;
using op = reference::e_vu_vector_op;
using vu_transfer_corpus::s_registers;

struct s_case
{
    std::uint32_t upper, i, q;
    std::string_view name;
    s_registers initial, expected;
    reference::s_vu_vector initial_acc, expected_acc;
    unsigned initial_latch, expected_latch;
};

template<typename t_visitor>
void visit(t_visitor&& run)
{
    struct s_operation
    {
        op operation;
        unsigned selector;
        std::string_view name;
        unsigned source; // 0..3 broadcast, 4 I, 5 Q, 6 vector.
        bool to_acc;
    };
    constexpr std::array<s_operation, 53> operations{{
        {op::add, 0x00000022u, "addi", 4, false},
        {op::add, 0x0000023eu, "addai", 4, true},
        {op::add, 0x00000020u, "addq", 5, false},
        {op::add, 0x0000023cu, "addaq", 5, true},
        {op::add, 0x0000003cu, "addax", 0, true},
        {op::add, 0x0000003du, "adday", 1, true},
        {op::add, 0x0000003eu, "addaz", 2, true},
        {op::add, 0x0000003fu, "addaw", 3, true},
        {op::sub, 0x00000026u, "subi", 4, false},
        {op::sub, 0x0000027eu, "subai", 4, true},
        {op::sub, 0x00000024u, "subq", 5, false},
        {op::sub, 0x0000027cu, "subaq", 5, true},
        {op::sub, 0x0000007cu, "subax", 0, true},
        {op::sub, 0x0000007du, "subay", 1, true},
        {op::sub, 0x0000007eu, "subaz", 2, true},
        {op::sub, 0x0000007fu, "subaw", 3, true},
        {op::mul, 0x0000001eu, "muli", 4, false},
        {op::mul, 0x000001feu, "mulai", 4, true},
        {op::mul, 0x0000001cu, "mulq", 5, false},
        {op::mul, 0x000001fcu, "mulaq", 5, true},
        {op::mul, 0x000001bcu, "mulax", 0, true},
        {op::mul, 0x000001bdu, "mulay", 1, true},
        {op::mul, 0x000001beu, "mulaz", 2, true},
        {op::mul, 0x000001bfu, "mulaw", 3, true},
        {op::madd, 0x00000023u, "maddi", 4, false},
        {op::madd, 0x0000023fu, "maddai", 4, true},
        {op::madd, 0x00000021u, "maddq", 5, false},
        {op::madd, 0x0000023du, "maddaq", 5, true},
        {op::madd, 0x000000bcu, "maddax", 0, true},
        {op::madd, 0x000000bdu, "madday", 1, true},
        {op::madd, 0x000000beu, "maddaz", 2, true},
        {op::madd, 0x000000bfu, "maddaw", 3, true},
        {op::msub, 0x00000027u, "msubi", 4, false},
        {op::msub, 0x0000027fu, "msubai", 4, true},
        {op::msub, 0x00000025u, "msubq", 5, false},
        {op::msub, 0x0000027du, "msubaq", 5, true},
        {op::msub, 0x000000fcu, "msubax", 0, true},
        {op::msub, 0x000000fdu, "msubay", 1, true},
        {op::msub, 0x000000feu, "msubaz", 2, true},
        {op::msub, 0x000000ffu, "msubaw", 3, true},
        {op::max, 0x0000002bu, "max", 6, false},
        {op::max, 0x0000001du, "maxi", 4, false},
        {op::max, 0x00000010u, "maxx", 0, false},
        {op::max, 0x00000011u, "maxy", 1, false},
        {op::max, 0x00000012u, "maxz", 2, false},
        {op::max, 0x00000013u, "maxw", 3, false},
        {op::mini, 0x0000002fu, "mini", 6, false},
        {op::mini, 0x0000001fu, "minii", 4, false},
        {op::mini, 0x00000014u, "minix", 0, false},
        {op::mini, 0x00000015u, "miniy", 1, false},
        {op::mini, 0x00000016u, "miniz", 2, false},
        {op::mini, 0x00000017u, "miniw", 3, false},
        {op::abs, 0x000001fdu, "abs", 6, false}
    }};
    constexpr std::array<reference::s_vu_vector, 3> left{{
        {0x3f800001u, 0x00800001u, 0x7fffffffu, 0xbf800000u},
        {0u, 0x80000000u, 1u, 0x807fffffu},
        {0x7f800000u, 0xff800000u, 0x7fffffffu, 0xffffffffu}
    }};
    constexpr std::array<reference::s_vu_vector, 3> right{{
        {0x3f7ffffeu, 0x80800000u, 0x40000000u, 0x3f000000u},
        {0x80000000u, 0u, 2u, 0x80000001u},
        {0x7f800001u, 0xff800001u, 0x7f7fffffu, 0xff7fffffu}
    }};
    constexpr std::array<std::uint32_t, 3> i_words{0x3f7ffffeu, 0x80000001u, 0x7f800001u};
    constexpr std::array<std::uint32_t, 3> q_words{0x40000000u, 0x00000001u, 0xff800001u};
    constexpr reference::s_vu_vector acc{0x7fffffffu, 0xffffffffu, 0xbf800000u, 0x3f800000u};
    for (const auto& operation : operations)
    {
        for (unsigned sample = 0u; sample < left.size(); ++sample)
        {
            for (unsigned layout = 0u; layout < 2u; ++layout)
            {
                auto initial = vu_transfer_corpus::initial(
                    {vu_transfer_corpus::e_transfer::move, 1u, 2u, 15u, sample});
                initial.vf[1] = left[sample];
                initial.vf[2] = right[sample];
                const unsigned fs = operation.to_acc && layout != 0u ? 0u : 1u;
                const unsigned fd = layout == 0u ? 3u : 0u;
                const bool unary = operation.operation == op::abs;
                const unsigned ft = unary ? fd : 2u;
                for (unsigned mask = 0u; mask < 16u; ++mask)
                {
                    const unsigned latch = layout == 0u ? 0u : 12u;
                    s_case item{operation.selector | (fs << 11u) | (ft << 16u) |
                        (mask << 21u) | (operation.to_acc || unary ? 0u : fd << 6u),
                        i_words[sample], q_words[sample], operation.name, initial, initial,
                        acc, acc, latch, latch};
                    const auto scalar = operation.source == 4u ? item.i : item.q;
                    if (unary || operation.operation == op::max || operation.operation == op::mini)
                    {
                        const auto mode = operation.source < 4u ?
                            static_cast<reference::e_vu_operand>(operation.source + 1u) :
                            operation.source == 6u ? reference::e_vu_operand::vector :
                            reference::e_vu_operand::scalar;
                        item.expected.vf[fd] = reference::evaluate_vu_vector_candidate(
                            operation.operation, mode, initial.vf[fs], initial.vf[ft],
                            scalar, acc, initial.vf[fd], mask, fd, 0u, 0u).value().value;
                    }
                    else
                    {
                        reference::s_vu_vector values{};
                        for (unsigned lane = 0u; lane < 4u; ++lane)
                        {
                            const unsigned bit = 8u >> lane;
                            if ((mask & bit) == 0u)
                            {
                                continue;
                            }
                            const auto a = initial.vf[fs][lane];
                            const auto b = operation.source < 4u ?
                                initial.vf[ft][operation.source] : scalar;
                            reference::vu_observed_fp::s_fmac_word result{};
                            if (operation.operation == op::madd || operation.operation == op::msub)
                            {
                                result = reference::evaluate_vu_observed_mac_lane(
                                    {acc[lane], (latch & bit) != 0u}, a, b,
                                    operation.operation == op::msub).final;
                            }
                            else if (operation.operation == op::mul)
                            {
                                result = reference::vu_observed_fp::multiply_word(a, b);
                            }
                            else
                            {
                                result = reference::vu_observed_fp::add_word(a, b ^
                                    (operation.operation == op::sub ? 0x80000000u : 0u));
                            }
                            values[lane] = result.bits;
                            if (operation.to_acc)
                            {
                                item.expected_latch = (item.expected_latch & ~bit) |
                                    (result.overflow ? bit : 0u);
                            }
                        }
                        if (operation.to_acc)
                        {
                            item.expected_acc = reference::specified_vu_vector_write(acc, values, mask, 1u);
                        }
                        else
                        {
                            item.expected.vf[fd] = reference::specified_vu_vector_write(
                                initial.vf[fd], values, mask, fd);
                        }
                    }
                    run(item);
                }
            }
        }
    }
}
}
