#pragma once

#include "scalar_scope.h"
#include "ee_decoder.h"
#include <ee_reference/reference.hpp>

namespace
{
bool compare_scalar_scope(ee::ee_memory& memory)
{
    std::size_t supported_words = 0u, refused_words = 0u, completed = 0u, refused = 0u;
    const bool ok = scalar_scope::visit([&](const scalar_scope::s_operation& op, std::uint32_t word)
    {
        const auto decoded = ee_reference::decode_ee(word);
        if (decoded.status != ee_reference::e_selector_status::recognized || !decoded.instruction ||
            decoded.instruction->name != op.name || ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID)
        {
            std::fprintf(stderr, "Scope decode mismatch %08x\n", static_cast<unsigned>(word));
            return false;
        }
        if (op.callback)
        {
            ++supported_words;
        }
        else
        {
            ++refused_words;
        }
        for (const auto value : edges)
        {
            ee::s_ee_cpu_state initial{};
            ee_reference::s_integer_local_state reference{};
            std::uint64_t salt = value ^ 0xa78231bfe9d511c9ULL;
            for (unsigned reg = 1u; reg < 32u; ++reg)
            {
                initial.m_gpr[reg] = {next_value(salt), next_value(salt)};
            }
            initial.m_gpr[1].m_lo = value;
            initial.m_hi = next_value(salt);
            initial.m_lo = next_value(salt);
            initial.m_hi1 = next_value(salt);
            initial.m_lo1 = next_value(salt);
            initial.m_sa = 63u;
            initial.m_pc = entry_pc;
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                reference.gpr[reg] = {initial.m_gpr[reg].m_lo, initial.m_gpr[reg].m_hi};
            }
            const auto before = reference.gpr;
            if (ee_reference::retire_integer_candidate(reference, word) !=
                ee_reference::e_integer_local_status::unsupported || reference.gpr != before)
            {
                return false;
            }
            auto cpu = initial;
            memory.write32(entry_pc, word);
            const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 1u);
            const auto expected = op.callback ? ee::e_ee_ram_result::RETURNED : ee::e_ee_ram_result::UNSUPPORTED;
            const auto pc = entry_pc + (op.callback ? 4u : 0u);
            if (result.m_result != expected || result.m_instructions != (op.callback ? 1u : 0u) ||
                result.m_pc != pc || cpu.m_pc != pc || result.m_opcode != word || result.m_tlb_writes != 0u ||
                memory.read32(entry_pc) != word || cpu.m_hi != initial.m_hi || cpu.m_lo != initial.m_lo ||
                cpu.m_hi1 != initial.m_hi1 || cpu.m_lo1 != initial.m_lo1 || cpu.m_sa != initial.m_sa)
            {
                return false;
            }
            auto comparison = initial;
#ifdef EE_REFERENCE_NATIVE_SCALAR
            if (op.callback)
            {
                const auto function = scalar_native::find(word);
                if (function == nullptr || function(&comparison, nullptr) != 3u ||
                    comparison.m_pc != pc || comparison.m_exit_reason != 3u ||
                    comparison.m_hi != initial.m_hi || comparison.m_lo != initial.m_lo ||
                    comparison.m_hi1 != initial.m_hi1 || comparison.m_lo1 != initial.m_lo1 ||
                    comparison.m_sa != initial.m_sa)
                {
                    return false;
                }
            }
#endif
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
#ifndef EE_REFERENCE_NATIVE_SCALAR
                if (op.callback)
                {
                    // Without a native oracle, check preservation only, not the destination result.
                    const auto dest = op.form == scalar_scope::f::shift ? (word >> 11u) & 31u : (word >> 16u) & 31u;
                    if (reg == dest && reg != 0u)
                    {
                        if (cpu.m_gpr[reg].m_hi != initial.m_gpr[reg].m_hi)
                        {
                            return false;
                        }
                        continue;
                    }
                }
#endif
                if (cpu.m_gpr[reg].m_lo != comparison.m_gpr[reg].m_lo ||
                    cpu.m_gpr[reg].m_hi != comparison.m_gpr[reg].m_hi)
                {
                    return false;
                }
            }
            if (op.callback)
            {
                ++completed;
            }
            else
            {
                ++refused;
            }
        }
        return true;
    });
    std::printf("scalar_scope supported_words=%zu refused_words=%zu completed=%zu refused=%zu\n",
        supported_words, refused_words, completed, refused);
    return ok && supported_words == 198u && refused_words == 18u && completed == 3168u && refused == 288u;
}
}
