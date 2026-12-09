#pragma once

#include <ee_reference/reference.hpp>
#include <ee_reference/vu_state.hpp>

#include <array>
#include <cstdint>
#include <string_view>

namespace vu_transfer_corpus
{
namespace reference = ee_reference;
using t_vf = std::array<reference::s_vu_vector, 32>;
using t_vi = std::array<std::uint16_t, 16>;
enum class e_transfer { move, mr32, mfir, mtir };

struct s_case
{
    e_transfer operation;
    unsigned source, destination, field, sample;
};

constexpr std::string_view name(e_transfer operation)
{
    switch (operation)
    {
    case e_transfer::move: return "move";
    case e_transfer::mr32: return "mr32";
    case e_transfer::mfir: return "mfir";
    case e_transfer::mtir: return "mtir";
    }
    return {};
}

constexpr std::uint32_t word(const s_case& item)
{
    const auto selector = item.operation == e_transfer::move ? 0x8000033cu :
        item.operation == e_transfer::mr32 ? 0x8000033du :
        item.operation == e_transfer::mfir ? 0x800003fdu : 0x800003fcu;
    return selector | (item.field << 21u) | (item.destination << 16u) | (item.source << 11u);
}

struct s_registers
{
    t_vf vf{};
    t_vi vi{};
};

constexpr s_registers initial(const s_case& item)
{
    constexpr std::array<std::uint32_t, 8> raw{
        0u, 0x80000000u, 0x12347fffu, 0xabcd8000u,
        0x7fffffffu, 0xffffffffu, 0x00000001u, 0x8765aaaau
    };
    s_registers state{};
    state.vf[0] = reference::specified_vf0;
    for (unsigned reg = 1u; reg < state.vf.size(); ++reg)
    {
        for (unsigned lane = 0u; lane < 4u; ++lane)
        {
            state.vf[reg][lane] = raw[(item.sample + reg + lane) % raw.size()] ^
                (reg << 16u);
        }
    }
    for (unsigned reg = 1u; reg < state.vi.size(); ++reg)
    {
        state.vi[reg] = static_cast<std::uint16_t>(0x1234u + reg);
    }
    if (item.operation == e_transfer::mfir && item.source != 0u)
    {
        state.vi[item.source] = static_cast<std::uint16_t>(raw[item.sample]);
    }
    return state;
}

// Projection of the pinned micro-execution transfer rules. No scheduling
// inference: compare only the final register result for an isolated pair.
constexpr s_registers project(s_registers state, const s_case& item)
{
    if (item.operation == e_transfer::mtir)
    {
        if (item.destination != 0u)
        {
            state.vi[item.destination] = static_cast<std::uint16_t>(state.vf[item.source][item.field]);
        }
    }
    else
    {
        auto result = state.vf[item.source];
        if (item.operation == e_transfer::mr32)
        {
            result = {result[1], result[2], result[3], result[0]};
        }
        else if (item.operation == e_transfer::mfir)
        {
            const auto value = static_cast<std::uint32_t>(reference::sign_extend(state.vi[item.source], 16u));
            result.fill(value);
        }
        state.vf[item.destination] = reference::specified_vu_vector_write(
            state.vf[item.destination], result, item.field, item.destination);
    }
    return state;
}

template<typename t_visitor>
void visit(t_visitor&& run)
{
    struct s_layout { unsigned source, destination; };
    constexpr std::array<s_layout, 6> vector_layouts{{
        {1u, 2u}, {1u, 1u}, {0u, 2u}, {1u, 0u}, {0u, 0u}, {31u, 30u}
    }};
    constexpr std::array<s_layout, 4> mfir_layouts{{
        {1u, 2u}, {15u, 31u}, {0u, 2u}, {1u, 0u}
    }};
    constexpr std::array<s_layout, 4> mtir_layouts{{
        {2u, 1u}, {31u, 15u}, {0u, 1u}, {2u, 0u}
    }};
    for (const auto& regs : vector_layouts)
    {
        for (unsigned mask = 0u; mask < 16u; ++mask)
        {
            run(s_case{e_transfer::move, regs.source, regs.destination, mask, 0u});
            run(s_case{e_transfer::mr32, regs.source, regs.destination, mask, 0u});
        }
    }
    for (unsigned sample = 0u; sample < 8u; ++sample)
    {
        for (const auto& regs : mfir_layouts)
        {
            for (unsigned mask = 0u; mask < 16u; ++mask)
            {
                run(s_case{e_transfer::mfir, regs.source, regs.destination, mask, sample});
            }
        }
        for (const auto& regs : mtir_layouts)
        {
            for (unsigned lane = 0u; lane < 4u; ++lane)
            {
                run(s_case{e_transfer::mtir, regs.source, regs.destination, lane, sample});
            }
        }
    }
}
}
