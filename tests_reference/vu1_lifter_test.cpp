#include <ee_reference/reference.hpp>
#include "ee_vu1_ir.h"

#include <array>
#include <bitset>
#include <cstdint>
#include <iostream>

namespace
{
namespace reference = ee_reference;
using t_code = std::array<std::uint8_t, ee::c_ee_vu1::k_memory_size>;
constexpr std::uint32_t upper_nop = 0x000002ffu;
constexpr std::uint32_t lower_nop = 0x8000033cu;
constexpr std::uint32_t end = 0x40000000u;
constexpr std::uint32_t literal = 0x80000000u;
constexpr std::array<std::uint32_t, 4> pcs{0u, 8u, 0x1ff8u, 0x3ff8u};

void install_pair(t_code& code, std::uint32_t pc, std::uint32_t lower, std::uint32_t upper)
{
    for (unsigned index = 0; index < 4; ++index)
    {
        code[pc + index] = static_cast<std::uint8_t>(lower >> (8u * index));
        code[pc + 4u + index] = static_cast<std::uint8_t>(upper >> (8u * index));
    }
}

constexpr std::uint32_t next_pc(std::uint32_t pc)
{
    return (pc + 8u) % 16384u;
}

bool check_branch_graph()
{
    // Distinct branch, delay and target pairs. Self-targeting and
    // delay-targeting branches need different terminating fixtures.
    constexpr std::array<std::uint32_t, 14> offsets{
        1u, 2u, 3u, 15u, 255u, 511u, 512u,
        1023u, 1024u, 1025u, 1535u, 1536u, 2045u, 2046u
    };
    std::size_t failures = 0;
    for (const auto pc : pcs)
    {
        for (const auto offset : offsets)
        {
            t_code code{};
            const auto lower = 0x40000000u | offset;
            const auto target = reference::vu_branch_target(reference::e_vu_unit::vu1, pc, lower);
            const auto delay = next_pc(pc);
            install_pair(code, pc, lower, upper_nop);
            install_pair(code, delay, lower_nop, upper_nop | end);
            install_pair(code, target, lower_nop, upper_nop);
            ee::s_ee_vu1_cfg_admission admission{};
            const auto program = ee::vu1_lift_program_ir(code, pc, false, 0u, &admission);
            std::bitset<2048> expected;
            expected.set(pc / 8u);
            expected.set(delay / 8u);
            expected.set(target / 8u);
            const bool passed = !program.m_ir.empty() && !admission.m_straight &&
                admission.m_graph_bounded && admission.m_reached == expected &&
                program.m_reached == expected;
            if (!passed && failures < 8u)
            {
                std::cerr << "VU1 CFG mismatch pc=" << pc << " offset=" << offset
                          << " target=" << target << " reached=" << admission.m_reached.count() << '\n';
            }
            failures += passed ? 0u : 1u;
        }
    }
    std::cout << "VU1 CFG branch cases=" << pcs.size() * offsets.size()
              << " failures=" << failures << '\n';
    return failures == 0;
}

bool check_literal_admission()
{
    constexpr std::array<std::uint32_t, 5> values{
        0u, 0xffffffffu, 0x400007ffu, 0x48000000u, 0x8000033cu
    };
    std::size_t failures = 0;
    for (const auto pc : pcs)
    {
        for (const auto lower : values)
        {
            t_code code{};
            const auto upper = upper_nop | end | literal;
            install_pair(code, pc, lower, upper);
            install_pair(code, next_pc(pc), lower_nop, upper_nop);
            const auto expected = reference::decode_vu_pair(lower, upper);
            ee::s_ee_vu1_cfg_admission admission{};
            const auto program = ee::vu1_lift_program_ir(code, pc, false, 0u, &admission);
            const bool passed = expected.lower.status == reference::e_selector_status::literal &&
                !program.m_ir.empty() && admission.m_straight && program.m_steps == 2u &&
                program.m_next_pc == next_pc(next_pc(pc));
            failures += passed ? 0u : 1u;
        }
    }
    std::cout << "VU1 literal admission cases=" << pcs.size() * values.size()
              << " failures=" << failures << '\n';
    return failures == 0;
}
}

int main()
{
    const bool branches = check_branch_graph();
    const bool literals = check_literal_admission();
    return branches && literals ? 0 : 1;
}
