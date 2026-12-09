#pragma once

#include <ee_reference/primary_constraints.hpp>
#include "ee_exceptions.h"
#include "ee_decoder.h"

namespace
{
bool compare_cop0_exceptions(ee::ee_memory& memory)
{
    using vector_kind = ee_reference::e_spec_exception_vector;
    std::size_t entry_matches = 0u, vector_differences = 0u, ce_differences = 0u;
    std::size_t returns = 0u, refusals = 0u;
    for (unsigned code = 0u; code <= 13u; ++code)
    {
        const bool tlb = code == 2u || code == 3u;
        const bool coprocessor = code == 11u;
        for (unsigned variant = 0u; variant < (tlb ? 2u : coprocessor ? 4u : 1u); ++variant)
        {
            const auto kind = code == 0u ? vector_kind::interrupt :
                tlb && variant == 0u ? vector_kind::refill : vector_kind::common;
            for (const bool bev : {false, true})
            {
                for (const bool nested : {false, true})
                {
                    if (code == 0u && nested)
                    {
                        continue;
                    }
                    for (const bool delay : {false, true})
                    {
                        for (const bool old_bd : {false, true})
                        {
                            for (const auto pc : {0x00001004u, 0x80002000u})
                            {
                                ee::s_ee_cpu_state initial{};
                                initial.m_pc = pc;
                                initial.m_cop0[12] = 0x00018c01u | (bev ? 0x00400000u : 0u) | (nested ? 2u : 0u);
                                initial.m_cop0[13] = 0x40018c20u | (old_bd ? 0x80000000u : 0u);
                                initial.m_cop0[14] = 0x12345678u;
                                initial.m_cop0[30] = 0x87654320u;
                                initial.m_cop0[8] = 0x11223344u;
                                initial.m_gpr[3] = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
                                const ee_reference::s_spec_exception_state previous{pc, initial.m_cop0[12],
                                    initial.m_cop0[13], initial.m_cop0[14], initial.m_cop0[30]};
                                const auto projected = ee_reference::specified_level1_entry(previous, code, kind, delay,
                                    coprocessor ? std::optional<unsigned>{variant} : std::nullopt);
                                if (!projected)
                                {
                                    return false;
                                }
                                const bool vector_gap = tlb && variant == 1u && !nested;
                                const bool ce_gap = coprocessor && variant != 0u;
                                auto expected = initial;
                                expected.m_pc = vector_gap ? ee_reference::specified_exception_vector(vector_kind::refill, previous.status) : projected->pc;
                                expected.m_cop0[12] = projected->status;
                                expected.m_cop0[13] = ce_gap ? projected->cause & ~0x30000000u : projected->cause;
                                expected.m_cop0[14] = projected->epc;
                                expected.m_cop0[30] = projected->error_epc;
                                if (code >= 1u && code <= 5u)
                                {
                                    expected.m_cop0[8] = 0x40001234u;
                                }
                                expected.m_exit_reason = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_EXCEPTION);
                                auto cpu = initial;
                                const auto actual = ee::ee_raise_exception(&cpu, nullptr, code, pc, delay ? 1u : 0u, 0x40001234u);
                                if (actual != expected.m_pc || cpu.m_pc != expected.m_pc || cpu.m_pad != pc ||
                                    cpu.m_exit_reason != expected.m_exit_reason || !same_cop0_state(cpu, expected) ||
                                    (cpu.m_pc != projected->pc) != vector_gap || (cpu.m_cop0[13] != projected->cause) != ce_gap)
                                {
                                    std::fprintf(stderr, "COP0 exception mismatch code=%u variant=%u nested=%u\n", code, variant, static_cast<unsigned>(nested));
                                    return false;
                                }
                                if (vector_gap)
                                {
                                    ++vector_differences;
                                }
                                else if (ce_gap)
                                {
                                    ++ce_differences;
                                }
                                else
                                {
                                    ++entry_matches;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    constexpr std::uint32_t eret_word = 0x42000018u;
    if (ee::decode(entry_pc, eret_word).valid != ee::e_ee_valid::VALID)
    {
        return false;
    }
    for (const bool bev : {false, true})
    {
        for (const auto levels : {0u, 2u, 4u, 6u})
        {
            for (const auto pc : {0u, 0x1000u, 0x80000000u, 0xfffffffcu})
            {
                ee::s_ee_cpu_state initial{};
                initial.m_pc = entry_pc;
                initial.m_cop0[12] = 0x00018c01u | levels | (bev ? 0x00400000u : 0u);
                initial.m_cop0[13] = 0xc0018c20u;
                initial.m_cop0[14] = pc;
                initial.m_cop0[30] = pc ^ 0x40000000u;
                initial.m_gpr[3] = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
                const auto projection = ee_reference::specified_eret(initial.m_cop0[12], initial.m_cop0[14], initial.m_cop0[30]);
                auto expected = initial;
                expected.m_pc = projection.pc;
                expected.m_cop0[12] = projection.status;
                expected.m_exit_reason = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                auto cpu = initial;
                if (ee::ee_exception_return(&cpu) != expected.m_pc || cpu.m_pc != expected.m_pc ||
                    cpu.m_exit_reason != expected.m_exit_reason || !same_cop0_state(cpu, expected))
                {
                    return false;
                }
                cpu = initial;
                memory.write32(entry_pc, eret_word);
                const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 2u);
                if (result.m_result != ee::e_ee_ram_result::UNSUPPORTED || result.m_instructions != 0u ||
                    result.m_pc != entry_pc || cpu.m_pc != entry_pc || result.m_opcode != eret_word ||
                    result.m_tlb_writes != 0u || memory.read32(entry_pc) != eret_word ||
                    cpu.m_exit_reason != initial.m_exit_reason || !same_cop0_state(cpu, initial))
                {
                    return false;
                }
                ++refusals;
#ifdef EE_REFERENCE_NATIVE_SCALAR
                cpu = initial;
                const auto function = scalar_native::find(eret_word);
                if (function == nullptr || function(&cpu, nullptr) != expected.m_exit_reason ||
                    cpu.m_pc != expected.m_pc || cpu.m_exit_reason != expected.m_exit_reason || !same_cop0_state(cpu, expected))
                {
                    std::fprintf(stderr, "Native ERET mismatch status=%08x\n", initial.m_cop0[12]);
                    return false;
                }
#endif
                ++returns;
            }
        }
    }
    std::printf("cop0_exception entry_matches=%zu vector_differences=%zu ce_differences=%zu eret=%zu callback_refusals=%zu\n",
        entry_matches, vector_differences, ce_differences, returns, refusals);
    return entry_matches == 464u && vector_differences == 32u && ce_differences == 96u && returns == 32u && refusals == 32u;
}
}
