#pragma once

#include "vu_fmac_corpus.h"
#include <ee_reference/vu_observed_arithmetic.hpp>

namespace vu_acc_corpus
{
namespace reference = ee_reference;
using op = reference::e_vu_vector_op;
using vu_transfer_corpus::s_registers;

struct s_case
{
    std::array<std::uint32_t, 2> upper;
    std::array<std::string_view, 2> names;
    s_registers initial, expected;
    reference::s_vu_vector initial_acc, expected_acc;
    unsigned initial_latch, expected_latch;
};

struct s_operation
{
    op operation;
    unsigned selector;
    std::string_view name;
    bool to_acc;
};

constexpr std::array<s_operation, 5> producers{{
    {op::add, 0x2bcu, "adda", true},
    {op::sub, 0x2fcu, "suba", true},
    {op::mul, 0x2beu, "mula", true},
    {op::madd, 0x2bdu, "madda", true},
    {op::msub, 0x2fdu, "msuba", true}
}};
constexpr std::array<s_operation, 4> consumers{{
    {op::madd, 0x29u, "madd", false},
    {op::msub, 0x2du, "msub", false},
    {op::madd, 0x2bdu, "madda", true},
    {op::msub, 0x2fdu, "msuba", true}
}};

constexpr std::uint32_t encode(const s_operation& operation, unsigned fs,
                               unsigned ft, unsigned fd, unsigned mask)
{
    return operation.selector | (fs << 11u) | (ft << 16u) |
        (mask << 21u) | (operation.to_acc ? 0u : fd << 6u);
}

inline void project(s_case& item, const s_operation& operation,
                    unsigned fs, unsigned ft, unsigned fd, unsigned mask)
{
    const auto a = item.expected.vf[fs];
    const auto b = item.expected.vf[ft];
    const auto prior_acc = item.expected_acc;
    const auto prior_latch = item.expected_latch;
    reference::s_vu_vector values{};
    for (unsigned lane = 0u; lane < 4u; ++lane)
    {
        const unsigned bit = 8u >> lane;
        if ((mask & bit) == 0u)
        {
            continue;
        }
        reference::vu_observed_fp::s_fmac_word result{};
        if (operation.operation == op::madd || operation.operation == op::msub)
        {
            result = reference::evaluate_vu_observed_mac_lane(
                {prior_acc[lane], (prior_latch & bit) != 0u}, a[lane], b[lane],
                operation.operation == op::msub).final;
        }
        else if (operation.operation == op::mul)
        {
            result = reference::vu_observed_fp::multiply_word(a[lane], b[lane]);
        }
        else
        {
            result = reference::vu_observed_fp::add_word(a[lane],
                b[lane] ^ (operation.operation == op::sub ? 0x80000000u : 0u));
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
        item.expected_acc = reference::specified_vu_vector_write(
            prior_acc, values, mask, 1u);
    }
    else
    {
        item.expected.vf[fd] = reference::specified_vu_vector_write(
            item.expected.vf[fd], values, mask, fd);
    }
}

template<typename t_visitor>
void visit(t_visitor&& run)
{
    // Distinguish an ordinary saturated word from an explicitly latched
    // overflow. Include product overflow, underflow and cancellation.
    constexpr std::array<reference::s_vu_vector, 3> left{{
        {0x7fffffffu, 0x00800000u, 0x3f800001u, 0xbf800000u},
        {0xffffffffu, 0x3f800000u, 0x00800001u, 0x40000000u},
        {0x3f800001u, 0x3f7ffffeu, 0x80000000u, 0x7f800000u}
    }};
    constexpr std::array<reference::s_vu_vector, 3> right{{
        {0x40000000u, 0x00800000u, 0x3f7ffffeu, 0x3f800000u},
        {0x40000000u, 0xbf800000u, 0x80800000u, 0x3f000000u},
        {0x3f7ffffeu, 0x3f800001u, 0x40000000u, 0x7f800000u}
    }};
    constexpr reference::s_vu_vector initial_acc{
        0x7fffffffu, 0xffffffffu, 0xbf800000u, 0x3f800000u
    };
    for (const auto& producer : producers)
    {
        for (const auto& consumer : consumers)
        {
            for (unsigned sample = 0u; sample < left.size(); ++sample)
            {
                auto initial = vu_transfer_corpus::initial(
                    {vu_transfer_corpus::e_transfer::move, 1u, 2u, 15u, sample});
                initial.vf[1] = left[sample];
                initial.vf[2] = right[sample];
                initial.vf[4] = {0x3f800000u, 0x3f000000u, 0xbf800000u, 0x40000000u};
                initial.vf[5] = {0x3f800000u, 0x40000000u, 0x3f800001u, 0x3f800000u};
                for (const auto latch : {0u, 8u, 4u, 12u})
                {
                    for (const auto first_mask : {0u, 5u, 10u, 15u})
                    {
                        for (const auto second_mask : {0u, 5u, 10u, 15u})
                        {
                            s_case item{
                                {encode(producer, 1u, 2u, 3u, first_mask),
                                 encode(consumer, 4u, 5u, 3u, second_mask)},
                                {producer.name, consumer.name}, initial, initial,
                                initial_acc, initial_acc, latch, latch};
                            project(item, producer, 1u, 2u, 3u, first_mask);
                            project(item, consumer, 4u, 5u, 3u, second_mask);
                            run(item);
                        }
                    }
                }
            }
        }
    }
}
}
