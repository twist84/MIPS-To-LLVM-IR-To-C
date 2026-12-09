#pragma once

#include "cop0_special_corpus.h"
#include <ee_reference/cop0_transfer.hpp>
#include "ee_runtime.h"
#include "ee_decoder.h"

namespace
{
bool compare_cop0_special(ee::ee_memory& memory)
{
    using bank = ee_reference::e_cop0_transfer_bank;
    using transfer_status = ee_reference::e_cop0_transfer_status;
    using value_status = ee_reference::e_cop0_transfer_value_status;
    constexpr std::array<std::uint32_t, 8> special_values{0u, 1u, 0x7fffffffu,
        0x80000000u, 0xffffffffu, 0x55555555u, 0xaaaaaaaau, 0x12345678u};
    std::size_t words = 0u, debug_cases = 0u, debug_unsupported = 0u, perf_cases = 0u, refused = 0u, active = 0u;
    const bool ok = cop0_special_corpus::visit([&](unsigned bank_index, unsigned selector,
        bool write, unsigned rt, std::uint32_t word)
    {
        const bool debug = bank_index == 24u;
        const bool counter = !debug && selector != 0u;
        const bool admitted = !debug || selector == 0u;
        const auto expected_bank = debug ? bank::debug : counter ? bank::performance_counter : bank::performance_control;
        const auto transfer = ee_reference::classify_cop0_transfer(word);
        if (transfer.status != transfer_status::recognized || transfer.bank != expected_bank ||
            transfer.index != (debug ? selector : selector >> 1u) || transfer.rt != rt ||
            transfer.write != write || ee::decode(entry_pc, word).valid != (admitted ? ee::e_ee_valid::VALID : ee::e_ee_valid::UNSUPPORTED))
        {
            return false;
        }
        ++words;
        for (const auto value : special_values)
        {
            ee::s_ee_cpu_state initial{};
            initial.m_pc = entry_pc;
            initial.m_cop0[24] = 0x12345678u ^ value;
            initial.m_cop0[25] = 0xabcdef01u;
            initial.m_gpr[3] = {0xdeadbeef00000000ULL | (value & (counter || debug ? 0xffffffffu : 0x7fffffffu)), 0xfedcba9876543210ULL};
            initial.m_gpr[31] = initial.m_gpr[3];
            ee::s_ee_runtime runtime{};
            runtime.m_perf_control = value & 0x000ffbfeu;
            runtime.m_perf_counter[0] = value;
            runtime.m_perf_counter[1] = ~value;
            const auto old_control = runtime.m_perf_control;
            const std::array<std::uint32_t, 2> old_counters{runtime.m_perf_counter[0], runtime.m_perf_counter[1]};
            auto expected_control = old_control;
            auto expected_counters = old_counters;
            auto expected = initial;
            // Only debug selector zero is admitted; it uses ordinary register 24.
            // No independently supplied debug-bank storage is available here.
            const auto read_value = debug ? initial.m_cop0[24] : counter ? old_counters[selector >> 1u] : old_control;
            const auto projection = ee_reference::project_cop0_transfer_value(word, true, read_value,
                initial.m_gpr[rt].m_lo, false);
            if (write)
            {
                if (projection.status != value_status::write_low32 || !projection.sync_p_for_guaranteed_update)
                {
                    return false;
                }
                const auto requested = static_cast<std::uint32_t>(projection.value);
                if (debug)
                {
                    expected.m_cop0[24] = requested;
                }
                else if (counter)
                {
                    expected_counters[selector >> 1u] = requested;
                    const auto undefined = ee_reference::project_cop0_transfer_value(word, true, read_value,
                        initial.m_gpr[rt].m_lo, true);
                    if (undefined.status != value_status::counter_value_undefined || !undefined.sync_p_for_guaranteed_update)
                    {
                        return false;
                    }
                    ++active;
                }
                else
                {
                    expected_control = requested & 0x800ffbfeu;
                }
            }
            else if (rt != 0u && projection.status == value_status::read_low64)
            {
                expected.m_gpr[rt].m_lo = projection.value;
            }
            else if (rt != 0u || projection.status != value_status::suppressed)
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
            ++refused;
            const auto perf_matches = [&]()
            {
                return runtime.m_perf_control == expected_control && runtime.m_perf_counter[0] == expected_counters[0] &&
                    runtime.m_perf_counter[1] == expected_counters[1];
            };
            if (!debug)
            {
                cpu = initial;
                if (ee::ee_cop0_perf_transfer(&cpu, &runtime, word) != 0u || !same_cop0_state(cpu, expected) ||
                    cpu.m_pc != initial.m_pc || cpu.m_exit_reason != initial.m_exit_reason || !perf_matches())
                {
                    return false;
                }
                ++perf_cases;
            }
            else
            {
                if (admitted)
                {
                    ++debug_cases;
                }
                else
                {
                    ++debug_unsupported;
                }
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            if (admitted)
            {
                runtime.m_perf_control = old_control;
                runtime.m_perf_counter[0] = old_counters[0];
                runtime.m_perf_counter[1] = old_counters[1];
                cpu = initial;
                const auto function = scalar_native::find(word);
                constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                if (function == nullptr || function(&cpu, &runtime) != dispatch || cpu.m_pc != entry_pc + 4u ||
                    cpu.m_exit_reason != dispatch || !same_cop0_state(cpu, expected) || !perf_matches())
                {
                    std::fprintf(stderr, "COP0 special native mismatch %08x\n", static_cast<unsigned>(word));
                    return false;
                }
            }
            else if (scalar_native::find(word) != nullptr)
            {
                return false;
            }
#endif
        }
        return true;
    });
    std::printf("cop0_special words=%zu debug_zero_cases=%zu debug_unsupported=%zu perf_cases=%zu callback_refusals=%zu active_counter_projection=%zu\n",
        words, debug_cases, debug_unsupported, perf_cases, refused, active);
    return ok && words == 60u && debug_cases == 48u && debug_unsupported == 288u && perf_cases == 144u && refused == 480u && active == 48u;
}
}
