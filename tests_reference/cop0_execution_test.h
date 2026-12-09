#pragma once

#include "cop0_corpus.h"
#include <ee_reference/cop0_transfer.hpp>
#include <ee_reference/cop0_register_effects.hpp>
#include "ee_decoder.h"
#include "ee_exceptions.h"

namespace
{
using t_cop0_selected = ee_reference::s_cop0_selected_registers;

t_cop0_selected selected_cop0(const ee::s_ee_cpu_state& cpu)
{
    return {cpu.m_cop0[4], cpu.m_cop0[6], cpu.m_cop0[1], cpu.m_cop0[9],
        cpu.m_cop0[11], cpu.m_cop0[13], cpu.m_cop0[16]};
}

bool same_cop0_state(const ee::s_ee_cpu_state& a, const ee::s_ee_cpu_state& b)
{
    for (unsigned reg = 0u; reg < 32u; ++reg)
    {
        if (a.m_cop0[reg] != b.m_cop0[reg])
        {
            return false;
        }
    }
    return same_hilo_state(a, b);
}

bool compare_cop0(ee::ee_memory& memory)
{
    using transfer_status = ee_reference::e_cop0_transfer_status;
    using value_status = ee_reference::e_cop0_transfer_value_status;
    using write_status = ee_reference::e_cop0_register_write_status;
    constexpr std::array<std::uint32_t, 16> cop0_edges{0u, 1u, 2u, 3u, 7u, 15u, 31u, 47u,
        0x7fffffffu, 0x80000000u, 0xffffffffu, 0x007ffff0u, 0xff800000u,
        0x00008000u, 0x70000fc0u, 0x00073007u};
    constexpr std::array<std::uint32_t, 4> cache_modes{0u, 2u, 3u, 7u};
    std::uint64_t seed = 0x56cfe2108d42ab79ULL;
    std::size_t words = 0u, cases = 0u, callback_matches = 0u, callback_refusals = 0u;
    std::size_t projected_matches = 0u, context_differences = 0u, config_differences = 0u;
    const bool ok = cop0_corpus::visit([&](unsigned index, bool write, unsigned rt, std::uint32_t word)
    {
        const auto transfer = ee_reference::classify_cop0_transfer(word);
        if (transfer.status != transfer_status::recognized || transfer.bank != ee_reference::e_cop0_transfer_bank::ordinary ||
            transfer.index != index || transfer.write != write || transfer.rt != rt ||
            ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID)
        {
            return false;
        }
        ++words;
        for (unsigned sample = 0u; sample < 80u; ++sample)
        {
            ee::s_ee_cpu_state initial{};
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
                initial.m_cop0[reg] = static_cast<std::uint32_t>(next_value(seed));
            }
            initial.m_gpr[0] = {};
            initial.m_hi = next_value(seed);
            initial.m_lo = next_value(seed);
            initial.m_hi1 = next_value(seed);
            initial.m_lo1 = next_value(seed);
            initial.m_sa = static_cast<std::uint32_t>(next_value(seed)) & 127u;
            initial.m_pc = entry_pc;
            auto value = sample < cop0_edges.size() ? cop0_edges[sample] : static_cast<std::uint32_t>(next_value(seed));
            if (index == 6u)
            {
                value %= 48u;
            }
            if (index == 16u)
            {
                value = (value & ~7u) | cache_modes[sample % cache_modes.size()];
            }
            if (write && rt != 0u)
            {
                initial.m_gpr[rt].m_lo = (initial.m_gpr[rt].m_lo & 0xffffffff00000000ULL) | value;
            }
            else if (!write)
            {
                initial.m_cop0[index] = value;
            }
            const auto projection = ee_reference::project_cop0_transfer_value(word, true,
                initial.m_cop0[index], initial.m_gpr[rt].m_lo, false);
            auto expected = initial;
            if (write)
            {
                if (projection.status != value_status::write_low32 || !projection.sync_p_for_guaranteed_update)
                {
                    return false;
                }
                const auto requested = static_cast<std::uint32_t>(projection.value);
                const auto projected = ee_reference::project_cop0_selected_write(selected_cop0(initial), index, requested);
                if (projected.status != write_status::projected && projected.status != write_status::read_only)
                {
                    return false;
                }
                auto actual = initial;
                ee::ee_cop0_write(&actual, index, requested);
                // Retain the existing raw-assignment model for the two audited discrepancies.
                // A discrepancy is reported as such, not counted as reference agreement.
                if (index == 4u || index == 16u)
                {
                    expected.m_cop0[index] = requested;
                }
                else
                {
                    const auto& state = projected.state;
                    expected.m_cop0[1] = state.random;
                    expected.m_cop0[4] = state.context;
                    expected.m_cop0[6] = state.wired;
                    expected.m_cop0[9] = state.count;
                    expected.m_cop0[11] = state.compare;
                    expected.m_cop0[13] = state.cause;
                    expected.m_cop0[16] = state.config;
                }
                if (!same_cop0_state(actual, expected))
                {
                    return false;
                }
                if (selected_cop0(actual) == projected.state)
                {
                    ++projected_matches;
                }
                else if (index == 4u)
                {
                    ++context_differences;
                }
                else if (index == 16u)
                {
                    ++config_differences;
                }
                else
                {
                    return false;
                }
            }
            else if (projection.status == value_status::read_low64 && rt != 0u)
            {
                expected.m_gpr[rt].m_lo = projection.value;
            }
            else if (projection.status != value_status::suppressed || rt != 0u)
            {
                return false;
            }
            auto cpu = initial;
            memory.write32(entry_pc, word);
            const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 2u);
            const bool supported = index == 6u || index == 11u || index == 13u;
            if (result.m_opcode != word || result.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                cpu.m_exit_reason != initial.m_exit_reason)
            {
                return false;
            }
            if (supported)
            {
                if (result.m_result != ee::e_ee_ram_result::RETURNED || result.m_instructions != 1u ||
                    result.m_pc != entry_pc + 4u || cpu.m_pc != entry_pc + 4u || !same_cop0_state(cpu, expected))
                {
                    return false;
                }
                ++callback_matches;
            }
            else
            {
                if (result.m_result != ee::e_ee_ram_result::UNSUPPORTED || result.m_instructions != 0u ||
                    result.m_pc != entry_pc || cpu.m_pc != entry_pc || !same_cop0_state(cpu, initial))
                {
                    return false;
                }
                ++callback_refusals;
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            cpu = initial;
            const auto function = scalar_native::find(word);
            constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
            if (function == nullptr || function(&cpu, nullptr) != dispatch || cpu.m_pc != entry_pc + 4u ||
                cpu.m_exit_reason != dispatch || !same_cop0_state(cpu, expected))
            {
                std::fprintf(stderr, "COP0 native mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#endif
            ++cases;
        }
        return true;
    });
    std::printf("cop0 words=%zu cases=%zu callback_matches=%zu callback_refusals=%zu write_projection_matches=%zu context_differences=%zu config_differences=%zu\n",
        words, cases, callback_matches, callback_refusals, projected_matches, context_differences, config_differences);
    return ok && words == 42u && cases == 3360u && callback_matches == 1440u && callback_refusals == 1920u &&
        projected_matches == 1200u && context_differences == 240u && config_differences == 240u;
}
}
