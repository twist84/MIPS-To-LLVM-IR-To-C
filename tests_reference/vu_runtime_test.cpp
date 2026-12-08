#include <ee_reference/reference.hpp>
#include "ee_runtime.h"

#include <array>
#include <cstdint>
#include <iostream>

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
}

int main()
{
    const bool fetch = check_fetch();
    const bool literal = check_literal_execution();
    const bool branch = check_branches();
    return fetch && literal && branch ? 0 : 1;
}
