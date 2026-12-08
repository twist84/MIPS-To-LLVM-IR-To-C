#pragma once

#include <ee_reference/cop0_register_effects.hpp>
#include "ee_runtime.h"

namespace
{
bool compare_cop0_clock()
{
    constexpr std::uint32_t ip7 = 0x8000u;
    constexpr std::array<std::uint32_t, 8> starts{0u, 1u, 47u, 0x7fffffffu,
        0x80000000u, 0xfffffffdu, 0xfffffffeu, 0xffffffffu};
    constexpr std::array<std::uint32_t, 8> distances{0u, 1u, 2u, 47u,
        0x7fffffffu, 0x80000000u, 0xfffffffeu, 0xffffffffu};
    constexpr std::array<std::uint64_t, 10> intervals{0u, 1u, 2u, 47u, 0x7fffffffULL,
        0xfffffffeULL, 0xffffffffULL, 0x100000000ULL, 0x100000001ULL, 0x200000000ULL};
    std::size_t clock_cases = 0u, legacy_matches = 0u, legacy_differences = 0u;
    for (const auto start : starts)
    {
        for (const auto distance : distances)
        {
            for (const auto elapsed : intervals)
            {
                for (const bool pending : {false, true})
                {
                    ee::s_ee_cpu_state initial{};
                    initial.m_cop0[9] = start;
                    initial.m_cop0[11] = start + distance;
                    initial.m_cop0[13] = 0x12340100u | (pending ? ip7 : 0u);
                    auto cpu = initial;
                    ee::s_ee_runtime runtime{};
                    if (!runtime.m_ee_cycle_scheduler.install_validated_source() ||
                        !runtime.m_ee_cycle_scheduler.publish_cycle(elapsed))
                    {
                        return false;
                    }
                    const auto advanced = ee_reference::project_cop0_count_advance(start,
                        initial.m_cop0[11], initial.m_cop0[13], elapsed);
                    auto expected = initial;
                    expected.m_cop0[9] = advanced.count;
                    expected.m_cop0[13] = advanced.cause;
                    ee::ee_cop0_clock_sync(&cpu, &runtime);
                    const auto matches = [&]()
                    {
                        return same_cop0_state(cpu, expected) && cpu.m_pc == expected.m_pc &&
                            cpu.m_exit_reason == expected.m_exit_reason && runtime.m_cop0_clock_initialized &&
                            runtime.m_cop0_clock_count == expected.m_cop0[9] &&
                            runtime.m_cop0_clock_compare == expected.m_cop0[11] &&
                            runtime.m_cop0_clock_ip7 == ((expected.m_cop0[13] & ip7) != 0u);
                    };
                    if (!matches() || runtime.m_cop0_clock_last != elapsed)
                    {
                        return false;
                    }
                    ee::ee_cop0_clock_sync(&cpu, &runtime);
                    if (!matches() || runtime.m_cop0_clock_last != elapsed)
                    {
                        return false;
                    }
                    // Compare acknowledges IP7; Count writes do not acknowledge it.
                    const auto count_value = advanced.count;
                    const auto compare_value = count_value + 1u;
                    ee::ee_cop0_clock_write(&cpu, &runtime, 11u, compare_value);
                    expected.m_cop0[11] = compare_value;
                    expected.m_cop0[13] &= ~ip7;
                    if (!matches() || !runtime.m_ee_cycle_scheduler.publish_cycle(elapsed + 1u))
                    {
                        return false;
                    }
                    ee::ee_cop0_clock_sync(&cpu, &runtime);
                    const auto second = ee_reference::project_cop0_count_advance(count_value,
                        compare_value, expected.m_cop0[13], 1u);
                    expected.m_cop0[9] = second.count;
                    expected.m_cop0[13] = second.cause;
                    if (!matches() || runtime.m_cop0_clock_last != elapsed + 1u)
                    {
                        return false;
                    }
                    ee::ee_cop0_clock_write(&cpu, &runtime, 9u, start);
                    expected.m_cop0[9] = start;
                    if (!matches() || runtime.m_cop0_clock_last != elapsed + 1u)
                    {
                        return false;
                    }
                    ++clock_cases;
                    if (elapsed <= 0xffffffffULL)
                    {
                        auto legacy = initial;
                        auto legacy_expected = initial;
                        legacy_expected.m_cop0[9] = advanced.count;
                        legacy_expected.m_cop0[13] = advanced.cause;
                        ee::ee_timer_tick(&legacy, static_cast<std::uint32_t>(elapsed));
                        // Legacy UINT32_MAX shortcut sets IP7 even when starting equal.
                        if (distance == 0u && elapsed == 0xffffffffULL && !pending)
                        {
                            if (same_cop0_state(legacy, legacy_expected))
                            {
                                return false;
                            }
                            legacy_expected.m_cop0[13] |= ip7;
                            ++legacy_differences;
                        }
                        else
                        {
                            ++legacy_matches;
                        }
                        if (!same_cop0_state(legacy, legacy_expected) || legacy.m_pc != initial.m_pc ||
                            legacy.m_exit_reason != initial.m_exit_reason)
                        {
                            return false;
                        }
                    }
                }
            }
        }
    }
    ee::s_ee_cpu_state cpu{};
    cpu.m_cop0[9] = 7u;
    cpu.m_cop0[11] = 8u;
    const auto initial = cpu;
    ee::s_ee_runtime runtime{};
    ee::ee_cop0_clock_sync(&cpu, nullptr);
    ee::ee_cop0_clock_sync(&cpu, &runtime);
    const bool unavailable = same_cop0_state(cpu, initial) && !runtime.m_cop0_clock_initialized &&
        !runtime.m_ee_cycle_scheduler.publish_cycle(1u);
    if (!runtime.m_ee_cycle_scheduler.install_validated_source() ||
        !runtime.m_ee_cycle_scheduler.publish_cycle(2u) || runtime.m_ee_cycle_scheduler.publish_cycle(1u))
    {
        return false;
    }
    ee::ee_cop0_clock_sync(&cpu, &runtime);
    const bool monotonic = runtime.m_cop0_clock_last == 2u && cpu.m_cop0[9] == 9u &&
        (cpu.m_cop0[13] & ip7) != 0u;
    std::printf("cop0_clock sequences=%zu legacy_matches=%zu legacy_differences=%zu unavailable=%u monotonic=%u\n",
        clock_cases, legacy_matches, legacy_differences, static_cast<unsigned>(unavailable), static_cast<unsigned>(monotonic));
    return clock_cases == 1280u && legacy_matches == 888u && legacy_differences == 8u && unavailable && monotonic;
}
}
