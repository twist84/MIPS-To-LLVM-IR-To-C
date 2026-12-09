#pragma once

#include "vu_transfer_corpus.h"

namespace vu_fmac_corpus
{
namespace reference = ee_reference;
using op = reference::e_vu_vector_op;
using operand = reference::e_vu_operand;
using vu_transfer_corpus::s_registers;
constexpr std::uint32_t lower_nop = 0x8000033cu;

struct s_case
{
    std::uint32_t upper;
    std::string_view name;
    s_registers initial, expected;
    reference::s_vu_vector acc;
};

template<typename t_visitor>
void visit(t_visitor&& run)
{
    struct s_operation
    {
        op operation;
        operand source;
        unsigned selector;
        std::string_view name;
    };
    constexpr std::array<s_operation, 17> operations{{
        {op::add, operand::vector, 0x28u, "add"},
        {op::sub, operand::vector, 0x2cu, "sub"},
        {op::mul, operand::vector, 0x2au, "mul"},
        {op::max, operand::vector, 0x2bu, "max"},
        {op::mini, operand::vector, 0x2fu, "mini"},
        {op::add, operand::x, 0x00u, "addx"},
        {op::add, operand::y, 0x01u, "addy"},
        {op::add, operand::z, 0x02u, "addz"},
        {op::add, operand::w, 0x03u, "addw"},
        {op::sub, operand::x, 0x04u, "subx"},
        {op::sub, operand::y, 0x05u, "suby"},
        {op::sub, operand::z, 0x06u, "subz"},
        {op::sub, operand::w, 0x07u, "subw"},
        {op::mul, operand::x, 0x18u, "mulx"},
        {op::mul, operand::y, 0x19u, "muly"},
        {op::mul, operand::z, 0x1au, "mulz"},
        {op::mul, operand::w, 0x1bu, "mulw"}
    }};
    constexpr reference::s_vu_vector acc{0x40000000u, 0xc0000000u, 0x40800000u, 0xc0800000u};
    constexpr reference::s_vu_vector lhs{0x3f800000u, 0x40000000u, 0x40800000u, 0x41000000u};
    constexpr reference::s_vu_vector rhs{0x3f000000u, 0x3e800000u, 0x3e000000u, 0x3d800000u};
    for (const auto& operation : operations)
    {
        for (const auto destination : {3u, 1u, 2u, 0u})
        {
            for (unsigned sample = 0u; sample < 2u; ++sample)
            {
                auto initial = vu_transfer_corpus::initial(
                    {vu_transfer_corpus::e_transfer::move, 1u, 2u, 15u, sample});
                initial.vf[1] = lhs;
                initial.vf[2] = rhs;
                if (sample != 0u)
                {
                    for (auto& lane : initial.vf[1])
                    {
                        lane ^= 0x80000000u;
                    }
                }
                for (unsigned mask = 0u; mask < 16u; ++mask)
                {
                    s_case item{
                        operation.selector | (destination << 6u) | (1u << 11u) |
                        (2u << 16u) | (mask << 21u),
                        operation.name, initial, initial, acc};
                    // All operands and arithmetic outcomes in this first
                    // corpus are exactly representable normal dyadic values.
                    // Flags are deliberately not compared at this boundary.
                    const auto result = reference::evaluate_vu_vector_candidate(
                        operation.operation, operation.source, initial.vf[1], initial.vf[2],
                        0u, acc, initial.vf[destination], mask, destination, 0u, 0u);
                    item.expected.vf[destination] = result.value().value;
                    run(item);
                }
            }
        }
    }
}
}
