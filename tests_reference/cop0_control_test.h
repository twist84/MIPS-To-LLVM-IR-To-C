#pragma once

#include <ee_reference/primary_constraints.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop0_control(ee::ee_memory& memory)
{
    std::size_t agreements = 0u, privilege_differences = 0u, refusals = 0u;
    for (const bool enable : {false, true})
    {
        const std::uint32_t word = enable ? 0x42000038u : 0x42000039u;
        if (ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID)
        {
            return false;
        }
        for (unsigned mode = 0u; mode < 3u; ++mode)
        {
            for (const auto levels : {0u, 2u, 4u, 6u})
            {
                for (const bool edi : {false, true})
                {
                    for (const bool eie : {false, true})
                    {
                        for (const bool bev : {false, true})
                        {
                            ee::s_ee_cpu_state initial{};
                            initial.m_pc = entry_pc;
                            initial.m_cop0[12] = 0x00008c01u | (mode << 3u) | levels |
                                (edi ? 0x00020000u : 0u) | (eie ? 0x00010000u : 0u) | (bev ? 0x00400000u : 0u);
                            initial.m_cop0[13] = 0xc0018c00u;
                            initial.m_gpr[3] = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
                            const auto projected = ee_reference::specified_ei_di(initial.m_cop0[12], enable);
                            auto expected = initial;
                            expected.m_cop0[12] = enable ? initial.m_cop0[12] | 0x10000u : initial.m_cop0[12] & ~0x10000u;
                            const bool difference = !edi && levels == 0u && mode != 0u && enable != eie;
                            if ((expected.m_cop0[12] != projected) != difference)
                            {
                                return false;
                            }
                            auto cpu = initial;
                            memory.write32(entry_pc, word);
                            const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 2u);
                            if (result.m_result != ee::e_ee_ram_result::UNSUPPORTED || result.m_instructions != 0u ||
                                result.m_pc != entry_pc || cpu.m_pc != entry_pc || result.m_opcode != word ||
                                result.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                                cpu.m_exit_reason != initial.m_exit_reason || !same_cop0_state(cpu, initial))
                            {
                                return false;
                            }
                            ++refusals;
#ifdef EE_REFERENCE_NATIVE_SCALAR
                            cpu = initial;
                            const auto function = scalar_native::find(word);
                            constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                            if (function == nullptr || function(&cpu, nullptr) != dispatch || cpu.m_pc != entry_pc + 4u ||
                                cpu.m_exit_reason != dispatch || !same_cop0_state(cpu, expected) ||
                                (cpu.m_cop0[12] != projected) != difference)
                            {
                                return false;
                            }
#endif
                            if (difference)
                            {
                                ++privilege_differences;
                            }
                            else
                            {
                                ++agreements;
                            }
                        }
                    }
                }
            }
        }
    }
    std::printf("cop0_control matches=%zu privilege_differences=%zu callback_refusals=%zu\n",
        agreements, privilege_differences, refusals);
    return agreements == 184u && privilege_differences == 8u && refusals == 192u;
}
}
