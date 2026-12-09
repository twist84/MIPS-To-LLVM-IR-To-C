#pragma once

#include <ee_reference/primary_constraints.hpp>
#include "ee_exceptions.h"
#include "ee_runtime.h"

namespace
{
bool compare_cop0_level2()
{
    using event = ee_reference::e_spec_level2_event;
    using recognition = ee::e_ee_perf_recognition;
    using result = ee::e_ee_perf_crossing_entry_result;
    std::size_t projections = 0u, recognition_cases = 0u, reference_only = 0u, erl_refusals = 0u;
    std::size_t commits = 0u, guards = 0u;
    for (const auto status_bits : {0u, 2u, 0x00400000u, 0x00400002u, 0x00800000u, 0x00800002u, 0x00c00000u, 0x00c00002u})
    {
        for (const auto cause_bits : {0u, 0x40070000u, 0x80008c20u, 0xffffffffu})
        {
            for (const auto cancelled_pc : {0u, 0x1004u, 0x80002000u, 0xfffffffcu})
            {
                for (const bool delay : {false, true})
                {
                    const ee_reference::s_spec_exception_state previous{cancelled_pc, status_bits, cause_bits, 0x12345678u, 0x87654320u};
                    const auto projected = ee_reference::specified_level2_entry(previous, event::counter, delay);
                    const auto actual = ee::ee_perf_project_exception_entry(status_bits, cause_bits, cancelled_pc, delay);
                    if (!projected || actual.m_status != projected->status || actual.m_cause != projected->cause ||
                        actual.m_vector != projected->pc || actual.m_error_epc != projected->error_epc || projected->epc != previous.epc)
                    {
                        return false;
                    }
                    ++projections;
                    for (const auto other : {event::nmi, event::debug})
                    {
                        // Reference-only scope: no production NMI/debug entry is exercised.
                        const auto model = ee_reference::specified_level2_entry(previous, other, delay);
                        if (!model || model->epc != previous.epc || model->error_epc != actual.m_error_epc)
                        {
                            return false;
                        }
                        ++reference_only;
                    }
                    auto blocked = previous;
                    blocked.status |= 4u;
                    for (const auto blocked_event : {event::counter, event::nmi, event::debug})
                    {
                        if (ee_reference::specified_level2_entry(blocked, blocked_event, delay))
                        {
                            return false;
                        }
                        ++erl_refusals;
                    }
                }
            }
        }
    }
    for (const bool enabled : {false, true})
    {
        for (const bool erl : {false, true})
        {
            for (unsigned overflow = 0u; overflow < 4u; ++overflow)
            {
                for (const bool reset_pending : {false, true})
                {
                    for (const bool nmi_pending : {false, true})
                    {
                        const std::uint32_t counters[2]{(overflow & 1u) ? 0x80000000u : 1u, (overflow & 2u) ? 0x80000000u : 2u};
                        const auto control = enabled ? 0x80000000u : 0u;
                        const auto status_bits = erl ? 4u : 0u;
                        const bool pending = ee_reference::specified_pcr_exception_pending(control, status_bits, counters[0], counters[1]);
                        const auto expected = overflow == 0u ? recognition::NO_PENDING_OVERFLOW :
                            reset_pending ? recognition::SUPERSEDED_RESET : !enabled ? recognition::COUNTING_DISABLED :
                            erl ? recognition::DEFERRED_ERL : nmi_pending ? recognition::DEFERRED_NMI : recognition::ELIGIBLE;
                        const auto actual = ee::ee_perf_plan_recognition(control, status_bits, counters, reset_pending, nmi_pending);
                        if (actual.m_result != expected || actual.m_overflow_mask != overflow ||
                            (!reset_pending && !nmi_pending && (actual.m_result == recognition::ELIGIBLE) != pending))
                        {
                            return false;
                        }
                        ++recognition_cases;
                    }
                }
            }
        }
    }
    // Supply a synthetic, exact one-event prefix and an explicit restored boundary.
    for (unsigned crossing = 1u; crossing < 4u; ++crossing)
    {
        for (const auto status_bits : {0u, 2u, 0x00400000u, 0x00400002u, 0x00800000u, 0x00800002u, 0x00c00000u, 0x00c00002u})
        {
            for (const bool delay : {false, true})
            {
                for (const auto cancelled_pc : {0x1004u, 0x80002000u})
                {
                    ee::s_ee_cpu_state initial{};
                    initial.m_pc = cancelled_pc - (delay ? 4u : 0u);
                    initial.m_exit_reason = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                    initial.m_cop0[12] = status_bits;
                    initial.m_cop0[13] = 0xc0018c20u;
                    initial.m_cop0[14] = 0x12345678u;
                    initial.m_cop0[30] = 0x87654320u;
                    initial.m_pad = 0x76543210u;
                    initial.m_gpr[3] = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
                    const auto projected = ee_reference::specified_level2_entry({cancelled_pc, status_bits,
                        initial.m_cop0[13], initial.m_cop0[14], initial.m_cop0[30]}, event::counter, delay);
                    if (!projected)
                    {
                        return false;
                    }
                    ee::s_ee_runtime runtime{};
                    runtime.m_perf_control = 0x80009826u;
                    runtime.m_perf_counter[0] = (crossing & 1u) ? 0x7fffffffu : 7u;
                    runtime.m_perf_counter[1] = (crossing & 2u) ? 0x7fffffffu : 11u;
                    ee::s_ee_perf_crossing_request request{};
                    request.m_control = runtime.m_perf_control;
                    request.m_status = status_bits;
                    request.m_before[0] = runtime.m_perf_counter[0];
                    request.m_before[1] = runtime.m_perf_counter[1];
                    request.m_boundary = {delay ? ee::e_ee_perf_restart_kind::DELAY_SLOT : ee::e_ee_perf_restart_kind::ORDINARY,
                        cancelled_pc, delay ? cancelled_pc - 4u : 0u, true};
                    if (!request.m_prefix.set(ee::e_ee_perf_event::PROCESSOR_CYCLE, 1u))
                    {
                        return false;
                    }
                    const auto refuse = [&](ee::s_ee_cpu_state cpu, const ee::s_ee_perf_crossing_request& candidate, result expected_result)
                    {
                        const auto prior = cpu;
                        const auto counter0 = runtime.m_perf_counter[0];
                        const auto counter1 = runtime.m_perf_counter[1];
                        const auto control = runtime.m_perf_control;
                        if (ee::ee_cop0_perf_commit_crossing(cpu, runtime, candidate) != expected_result ||
                            !same_cop0_state(cpu, prior) || cpu.m_pc != prior.m_pc || cpu.m_pad != prior.m_pad ||
                            cpu.m_exit_reason != prior.m_exit_reason || runtime.m_perf_control != control ||
                            runtime.m_perf_counter[0] != counter0 || runtime.m_perf_counter[1] != counter1)
                        {
                            return false;
                        }
                        ++guards;
                        return true;
                    };
                    if (!refuse(initial, request, result::UNAVAILABLE_SOURCE) ||
                        !runtime.m_ee_cycle_scheduler.install_validated_source() ||
                        !runtime.m_ee_cycle_scheduler.configure_perf_event_capabilities(ee::k_ee_perf_cycle_event_mask))
                    {
                        return false;
                    }
                    auto changed = request;
                    changed.m_before[0] ^= 1u;
                    if (!refuse(initial, changed, result::STALE_SNAPSHOT))
                    {
                        return false;
                    }
                    changed = request;
                    changed.m_boundary.m_architectural_state_restored = false;
                    if (!refuse(initial, changed, result::ENTRY_REJECTED))
                    {
                        return false;
                    }
                    changed = request;
                    changed.m_nmi_pending = true;
                    if (!refuse(initial, changed, result::ENTRY_REJECTED))
                    {
                        return false;
                    }
                    changed = request;
                    changed.m_reset_pending = true;
                    if (!refuse(initial, changed, result::ENTRY_REJECTED))
                    {
                        return false;
                    }
                    auto wrong_pc = initial;
                    wrong_pc.m_pc += 4u;
                    if (!refuse(wrong_pc, request, result::UNSAFE_LIVE_STATE))
                    {
                        return false;
                    }
                    auto cpu = initial;
                    auto expected = initial;
                    expected.m_pc = projected->pc;
                    expected.m_cop0[12] = projected->status;
                    expected.m_cop0[13] = projected->cause;
                    expected.m_cop0[14] = projected->epc;
                    expected.m_cop0[30] = projected->error_epc;
                    expected.m_exit_reason = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_LEVEL2_EXCEPTION);
                    const auto plan = ee::ee_cop0_perf_preflight_crossing(cpu, runtime, request);
                    if (plan.m_result != result::READY || plan.m_crossing.m_crossing_mask != crossing ||
                        ee::ee_cop0_perf_commit_crossing(cpu, runtime, request) != result::COMMITTED ||
                        !same_cop0_state(cpu, expected) || cpu.m_pc != expected.m_pc || cpu.m_pad != expected.m_pad ||
                        cpu.m_exit_reason != expected.m_exit_reason || runtime.m_perf_control != request.m_control ||
                        runtime.m_perf_counter[0] != request.m_before[0] + 1u || runtime.m_perf_counter[1] != request.m_before[1] + 1u)
                    {
                        return false;
                    }
                    ++commits;
                }
            }
        }
    }
    std::printf("cop0_level2 projections=%zu recognition=%zu commits=%zu guards=%zu reference_only=%zu erl_refusals=%zu\n",
        projections, recognition_cases, commits, guards, reference_only, erl_refusals);
    return projections == 256u && recognition_cases == 64u && commits == 96u && guards == 576u &&
        reference_only == 512u && erl_refusals == 768u;
}
}
