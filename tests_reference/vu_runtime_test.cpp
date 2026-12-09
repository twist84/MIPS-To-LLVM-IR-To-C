#include <ee_reference/reference.hpp>
#include <ee_reference/vu_state.hpp>
#include "ee_runtime.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>

namespace
{
namespace reference = ee_reference;
constexpr std::uint32_t upper_nop = 0x000002ffu;
constexpr std::uint32_t lower_nop = 0x8000033cu;
constexpr std::array<std::uint32_t, 4> pcs{0u, 8u, 0x7f8u, 0xff8u};
constexpr std::array<std::uint32_t, 5> literals{
    0u, 0xffffffffu, 0x400007ffu, 0x48000000u, 0x8000033cu
};
constexpr auto complete = static_cast<std::uint32_t>(ee::e_ee_vu0_sync_result::COMPLETE);

void write_word(std::uint8_t* bytes, std::uint32_t word)
{
    for (unsigned index = 0; index < 4; ++index)
    {
        bytes[index] = static_cast<std::uint8_t>(word >> (index * 8u));
    }
}

void install_pair(ee::s_ee_vu0_state& state, std::uint32_t pc,
                  std::uint32_t lower, std::uint32_t upper)
{
    write_word(&state.m_micro_memory[pc], lower);
    write_word(&state.m_micro_memory[pc + 4u], upper);
}

std::uint32_t next_pc(std::uint32_t pc)
{
    return (pc + 8u) & (ee::EE_VU0_MICRO_MEMORY_SIZE - 1u);
}

// Reference stores I/E/M/D/T in raw order; runtime stores I in bit 0.
std::uint32_t normalized_flags(std::uint32_t raw)
{
    std::uint32_t result = 0;
    for (unsigned bit = 0; bit < 5; ++bit)
    {
        result |= ((raw >> bit) & 1u) << (4u - bit);
    }
    return result;
}

bool check_fetch()
{
    std::size_t cases = 0;
    std::size_t failures = 0;
    for (const auto pc : pcs)
    {
        for (std::uint32_t control = 0; control < 32; ++control)
        {
            for (const auto lower : literals)
            {
                ee::s_ee_vu0_state state{};
                ee::s_ee_vu0_micro_instruction pair{};
                const auto upper = upper_nop | (control << 27);
                state.m_micro_pc = pc;
                install_pair(state, pc, lower, upper);
                const auto expected = reference::decode_vu_pair(lower, upper);
                const auto status = ee::ee_vu0_fetch_micro_instruction(&state, &pair);
                const bool passed = status == complete && pair.m_pc == pc &&
                    pair.m_lower == expected.lower.raw && pair.m_upper == expected.upper.raw &&
                    pair.m_flags == normalized_flags(expected.control_bits) &&
                    state.m_micro_pc == next_pc(pc);
                ++cases;
                failures += passed ? 0u : 1u;
            }
        }
    }
    std::cout << "VU0 runtime fetch cases=" << cases << " failures=" << failures << '\n';
    return failures == 0;
}

bool check_literal_execution()
{
    std::size_t cases = 0;
    std::size_t failures = 0;
    for (const auto pc : pcs)
    {
        for (const auto lower : literals)
        {
            ee::s_ee_cpu_state cpu{};
            ee::s_ee_vu0_state state{};
            ee::s_ee_vu0_ialu_engine engine{};
            state.m_vpu_status = 1u;
            state.m_micro_pc = pc;
            state.m_vi[21] = 0x3f800000u;
            const auto upper = upper_nop | 0x80000000u;
            install_pair(state, pc, lower, upper);
            const auto expected = reference::decode_vu_pair(lower, upper);
            const auto status = ee::ee_vu0_execute_ialu_callback(
                &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
            const bool passed = expected.lower.status == reference::e_selector_status::literal &&
                status == complete && state.m_vi[21] == expected.lower.raw &&
                state.m_micro_pc == next_pc(pc) && state.m_branch == 0u;
            ++cases;
            failures += passed ? 0u : 1u;
        }
    }
    std::cout << "VU0 literal execution cases=" << cases << " failures=" << failures << '\n';
    return failures == 0;
}

bool check_branches()
{
    std::size_t cases = 0;
    std::size_t failures = 0;
    for (const auto pc : pcs)
    {
        for (std::uint32_t offset = 0; offset < 2048u; ++offset)
        {
            ee::s_ee_cpu_state cpu{};
            ee::s_ee_vu0_state state{};
            ee::s_ee_vu0_ialu_engine engine{};
            state.m_vpu_status = 1u;
            state.m_micro_pc = pc;
            const auto lower = 0x40000000u | offset;
            const auto expected = reference::vu_branch_target(reference::e_vu_unit::vu0, pc, lower);
            install_pair(state, pc, lower, upper_nop);
            // Delay pair is intentionally inert. The target is not executed.
            install_pair(state, next_pc(pc), lower_nop, upper_nop);
            const auto status = ee::ee_vu0_execute_ialu_callback(
                &engine, &cpu, &state, 2u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
            const bool passed = status == complete && state.m_micro_pc == expected &&
                state.m_tpc == expected / 8u && state.m_branch == 0u;
            if (!passed && failures < 8u)
            {
                std::cerr << "VU0 branch mismatch pc=" << pc << " offset=" << offset
                          << " expected=" << expected << " actual=" << state.m_micro_pc
                          << " status=" << status << '\n';
            }
            ++cases;
            failures += passed ? 0u : 1u;
        }
    }
    std::cout << "VU0 runtime branch cases=" << cases << " failures=" << failures << '\n';
    return failures == 0;
}

// Independent architectural VI result, with a separate production backing
// word preservation check. Each fixture starts without pending dependencies.
bool check_integer_execution()
{
    using op = reference::e_vu_integer_op;
    struct s_layout
    {
        unsigned is, it, id;
    };
    constexpr std::array<s_layout, 8> layouts{{
        {1u, 2u, 3u}, {1u, 2u, 1u}, {1u, 2u, 2u}, {15u, 15u, 15u},
        {0u, 2u, 3u}, {1u, 0u, 3u}, {1u, 2u, 0u}, {0u, 0u, 0u}
    }};
    constexpr std::array<std::uint16_t, 8> values{
        0u, 1u, 0x7fffu, 0x8000u, 0x8001u, 0xffffu, 0xaaaau, 0x5555u
    };
    constexpr std::array<unsigned, 12> immediates{
        0u, 1u, 0x7ffu, 0x800u, 0xfffu, 0x1000u, 0x1fffu, 0x2000u,
        0x3fffu, 0x4000u, 0x7ffeu, 0x7fffu
    };
    struct s_operation
    {
        op operation;
        std::uint32_t selector;
        std::string_view name;
    };
    constexpr std::array<s_operation, 4> binary{{
        {op::add, 0x30u, "iadd"}, {op::sub, 0x31u, "isub"},
        {op::bit_and, 0x34u, "iand"}, {op::bit_or, 0x35u, "ior"}
    }};
    std::size_t cases = 0;
    std::size_t failures = 0;
    std::size_t zero_destinations = 0;
    const auto run = [&](op operation, std::string_view name, std::uint32_t word,
                         unsigned is, unsigned it, unsigned destination,
                         std::uint16_t a, std::uint16_t b, int immediate, bool immediate_form)
    {
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_vu0_state state{};
        ee::s_ee_vu0_ialu_engine engine{};
        state.m_vpu_status = 1u;
        for (unsigned index = 0; index < 16u; ++index)
        {
            state.m_vi[index] = 0xa5001234u + (index << 16u) + index;
        }
        // Deliberately leave VI0 backing dirty. Alias values are read from
        // the completed initial register snapshot, not from independent inputs.
        if (is != 0u)
        {
            state.m_vi[is] = (state.m_vi[is] & 0xffff0000u) | a;
        }
        if (!immediate_form && it != 0u && it != is)
        {
            state.m_vi[it] = (state.m_vi[it] & 0xffff0000u) | b;
        }
        const auto read = [&](unsigned index) -> std::uint16_t
        {
            return index == 0u ? std::uint16_t{0} : static_cast<std::uint16_t>(state.m_vi[index]);
        };
        const auto expected = reference::specified_vu_integer(
            operation, read(is), immediate_form ? immediate : static_cast<int>(read(it)), destination);
        std::array<std::uint32_t, 16> expected_backing{};
        for (unsigned index = 0; index < expected_backing.size(); ++index)
        {
            expected_backing[index] = state.m_vi[index];
        }
        if (expected && destination != 0u)
        {
            expected_backing[destination] = (expected_backing[destination] & 0xffff0000u) | *expected;
        }
        const auto decoded = reference::decode_vu_pair(word, upper_nop);
        install_pair(state, 0u, word, upper_nop);
        const auto status = ee::ee_vu0_execute_ialu_callback(
            &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
        bool passed = expected.has_value() && decoded.lower.instruction != nullptr &&
            decoded.lower.instruction->name == name && status == complete &&
            state.m_micro_pc == 8u && state.m_tpc == 1u && state.m_branch == 0u;
        for (unsigned index = 0; index < expected_backing.size(); ++index)
        {
            passed = (state.m_vi[index] == expected_backing[index]) && passed;
        }
        if (!passed && failures < 8u)
        {
            std::cerr << "VU0 integer mismatch word=" << std::hex << word << std::dec
                      << " is=" << is << " it=" << it << " destination=" << destination
                      << " a=" << a << " b=" << b << " immediate=" << immediate << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
        zero_destinations += destination == 0u ? 1u : 0u;
    };
    for (const auto& regs : layouts)
    {
        for (const auto a : values)
        {
            for (const auto b : values)
            {
                for (const auto& entry : binary)
                {
                    const auto word = 0x80000000u | (regs.it << 16u) | (regs.is << 11u) |
                        (regs.id << 6u) | entry.selector;
                    run(entry.operation, entry.name, word, regs.is, regs.it, regs.id, a, b, 0, false);
                }
            }
            for (int immediate = -16; immediate <= 15; ++immediate)
            {
                const auto word = 0x80000032u | (regs.id << 16u) | (regs.is << 11u) |
                    ((static_cast<std::uint32_t>(immediate) & 31u) << 6u);
                run(op::addi, "iaddi", word, regs.is, regs.id, regs.id, a, 0u, immediate, true);
            }
            for (const auto immediate : immediates)
            {
                const auto fields = (regs.id << 16u) | (regs.is << 11u) |
                    ((immediate & 0x7800u) << 10u) | (immediate & 0x7ffu);
                run(op::addiu, "iaddiu", 0x10000000u | fields,
                    regs.is, regs.id, regs.id, a, 0u, static_cast<int>(immediate), true);
                run(op::subiu, "isubiu", 0x12000000u | fields,
                    regs.is, regs.id, regs.id, a, 0u, static_cast<int>(immediate), true);
            }
        }
    }
    std::cout << "VU0 integer execution cases=" << cases
              << " zero_destinations=" << zero_destinations << " failures=" << failures << '\n';
    return failures == 0u && cases == 5632u && zero_destinations == 1408u;
}
}

int main()
{
    const bool fetch = check_fetch();
    const bool literal = check_literal_execution();
    const bool branch = check_branches();
    const bool integer = check_integer_execution();
    return fetch && literal && branch && integer ? 0 : 1;
}
