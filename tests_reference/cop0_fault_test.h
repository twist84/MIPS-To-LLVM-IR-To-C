#pragma once

#include <ee_reference/primary_constraints.hpp>
#include "ee_memory_fault_commit.h"

namespace
{
bool compare_cop0_faults()
{
    using fault_kind = ee_reference::e_spec_address_fault;
    using access_kind = ee::e_ee_access_status;
    using commit_result = ee::e_ee_memory_fault_commit_result;
    std::size_t eligibility = 0u, interrupt_entries = 0u, interrupt_refusals = 0u;
    for (unsigned control = 0u; control < 16u; ++control)
    {
        const auto status_control = (control & 7u) | ((control & 8u) << 13u);
        for (unsigned mask = 0u; mask < 256u; ++mask)
        {
            for (unsigned pending = 0u; pending < 256u; ++pending)
            {
                ee::s_ee_cpu_state cpu{};
                cpu.m_cop0[12] = status_control | (mask << 8u);
                cpu.m_cop0[13] = pending << 8u;
                const auto reference = ee_reference::specified_pending_irq(cpu.m_cop0[12], cpu.m_cop0[13]);
                if (ee::ee_interrupts_enabled(&cpu) != (reference != 0u) ||
                    ee::ee_pending_interrupts(&cpu) != (cpu.m_cop0[12] & cpu.m_cop0[13] & 0x8c00u))
                {
                    return false;
                }
                ++eligibility;
            }
        }
    }
    for (unsigned control = 0u; control < 16u; ++control)
    {
        for (unsigned mask = 0u; mask < 8u; ++mask)
        {
            for (unsigned pending = 0u; pending < 8u; ++pending)
            {
                for (const bool bev : {false, true})
                {
                    for (const bool delay : {false, true})
                    {
                        const auto irq_bits = [](unsigned bits)
                        {
                            return ((bits & 3u) << 10u) | ((bits & 4u) << 13u);
                        };
                        ee::s_ee_cpu_state cpu{};
                        cpu.m_pc = 0x1004u;
                        cpu.m_cop0[12] = (control & 7u) | ((control & 8u) << 13u) |
                            irq_bits(mask) | (bev ? 0x00400000u : 0u);
                        cpu.m_cop0[13] = irq_bits(pending) | 0x40010000u;
                        cpu.m_cop0[14] = 0x12345678u;
                        cpu.m_cop0[30] = 0x87654320u;
                        const auto initial = cpu;
                        const auto previous = ee_reference::s_spec_exception_state{cpu.m_pc, cpu.m_cop0[12],
                            cpu.m_cop0[13], cpu.m_cop0[14], cpu.m_cop0[30]};
                        const auto projection = ee_reference::specified_level1_entry(previous, 0u,
                            ee_reference::e_spec_exception_vector::interrupt, delay);
                        const auto vector = ee::ee_check_interrupts(&cpu, nullptr, initial.m_pc, delay ? 1u : 0u);
                        auto expected = initial;
                        if (projection)
                        {
                            expected.m_pc = projection->pc;
                            expected.m_cop0[12] = projection->status;
                            expected.m_cop0[13] = projection->cause;
                            expected.m_cop0[14] = projection->epc;
                            expected.m_exit_reason = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_EXCEPTION);
                            expected.m_pad = initial.m_pc;
                            ++interrupt_entries;
                        }
                        else
                        {
                            ++interrupt_refusals;
                        }
                        if (vector != (projection ? projection->pc : 0u) || cpu.m_pc != expected.m_pc ||
                            cpu.m_pad != expected.m_pad || cpu.m_exit_reason != expected.m_exit_reason || !same_cop0_state(cpu, expected))
                        {
                            return false;
                        }
                    }
                }
            }
        }
    }
    std::size_t plans = 0u, commits = 0u, controls = 0u;
    constexpr std::array fault_kinds{fault_kind::refill, fault_kind::invalid, fault_kind::modified, fault_kind::address_error};
    constexpr std::array access_kinds{access_kind::TLB_REFILL, access_kind::TLB_INVALID, access_kind::TLB_MODIFIED, access_kind::ADDRESS_ERROR};
    for (unsigned kind_index = 0u; kind_index < fault_kinds.size(); ++kind_index)
    {
        const auto kind = fault_kinds[kind_index];
        for (const bool store : {false, true})
        {
            if (kind == fault_kind::modified && !store)
            {
                continue;
            }
            for (const auto address : {0u, 1u, 0x1fffu, 0x2000u, 0x40001234u, 0x7fffffffu, 0x80000000u, 0xffffffffu})
            {
                for (const auto context : {0u, 0xffffffffu, 0x12345678u, 0xff800000u})
                {
                    for (const std::uint8_t asid : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{0x42}, std::uint8_t{255}})
                    {
                        for (const auto status : {0u, 2u, 0x00400000u, 0x00400002u})
                        {
                            const auto ref = ee_reference::specified_address_fault(kind, store, address, context, asid);
                            const auto actual = ee::ee_plan_memory_fault(access_kinds[kind_index], store, address, status, context, 0x12344000u | asid);
                            if (!ref || !actual.m_valid || actual.m_code != ref->exception_code || actual.m_bad_vaddr != ref->bad_vaddr ||
                                actual.m_vector != ee_reference::specified_exception_vector(ref->vector, status) ||
                                actual.m_update_tlb_registers != ref->context.has_value() ||
                                (ref->context && (actual.m_context != *ref->context || !ref->entry_hi || actual.m_entry_hi != *ref->entry_hi)))
                            {
                                return false;
                            }
                            ++plans;
                        }
                    }
                }
            }
            for (const auto page_address : {0x40000000u, 0x40001000u})
            {
                for (const auto status : {0u, 2u, 0x00400000u, 0x00400002u})
                {
                    for (const bool delay : {false, true})
                    {
                        ee::c_ee_tlb table{};
                        if (kind == fault_kind::invalid || kind == fault_kind::modified)
                        {
                            const auto lo = kind == fault_kind::invalid ? 0x10u : 0x12u;
                            if (!table.write(0u, 0u, 0x40000042u, lo, lo))
                            {
                                return false;
                            }
                        }
                        const auto address = page_address + (kind == fault_kind::address_error ? 1u : 0u);
                        ee::s_ee_cpu_state cpu{};
                        cpu.m_pc = delay ? 0x1000u : 0x1004u;
                        cpu.m_exit_reason = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                        cpu.m_cop0[12] = status;
                        cpu.m_cop0[13] = 0xc0018c00u;
                        cpu.m_cop0[14] = 0x12345678u;
                        cpu.m_cop0[30] = 0x87654320u;
                        cpu.m_cop0[4] = 0xabcdeff0u;
                        cpu.m_cop0[10] = 0x12344042u;
                        cpu.m_cop0[16] = 3u;
                        cpu.m_gpr[3] = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
                        const auto initial = cpu;
                        const auto ref = ee_reference::specified_address_fault(kind, store, address, cpu.m_cop0[4], 0x42u);
                        if (!ref)
                        {
                            return false;
                        }
                        const auto projection = ee_reference::specified_level1_entry({0x1004u, status, cpu.m_cop0[13],
                            cpu.m_cop0[14], cpu.m_cop0[30]}, ref->exception_code, ref->vector, delay);
                        if (!projection)
                        {
                            return false;
                        }
                        auto expected = cpu;
                        expected.m_pc = projection->pc;
                        expected.m_cop0[12] = projection->status;
                        expected.m_cop0[13] = projection->cause;
                        expected.m_cop0[14] = projection->epc;
                        expected.m_cop0[30] = projection->error_epc;
                        expected.m_cop0[8] = ref->bad_vaddr;
                        if (ref->context && ref->entry_hi)
                        {
                            expected.m_cop0[4] = *ref->context;
                            expected.m_cop0[10] = *ref->entry_hi;
                        }
                        expected.m_pad = 0x1004u;
                        expected.m_exit_reason = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_EXCEPTION);
                        ee::s_ee_memory_fault_request request{};
                        request.m_kind = ee::e_ee_memory_request_kind::DATA;
                        request.m_data_kind = ee::e_ee_data_access_kind::WORD;
                        request.m_address = address;
                        request.m_faulting_pc = 0x1004u;
                        request.m_branch_pc = delay ? 0x1000u : 0u;
                        request.m_write_access = store;
                        request.m_in_delay_slot = delay;
                        request.m_architectural_state_restored = true;
                        bool actual_delay = !delay;
                        if (ee::ee_commit_memory_fault_at_boundary(cpu, actual_delay, table, request) != commit_result::COMMITTED ||
                            actual_delay != delay || cpu.m_pc != expected.m_pc || cpu.m_pad != expected.m_pad ||
                            cpu.m_exit_reason != expected.m_exit_reason || !same_cop0_state(cpu, expected))
                        {
                            std::fprintf(stderr, "COP0 strict fault mismatch kind=%u status=%08x\n", kind_index, status);
                            return false;
                        }
                        // Refusal controls must not change CPU or caller-owned delay state.
                        cpu = initial;
                        request.m_architectural_state_restored = false;
                        actual_delay = !delay;
                        if (ee::ee_commit_memory_fault_at_boundary(cpu, actual_delay, table, request) != commit_result::UNSAFE_BOUNDARY ||
                            actual_delay == delay || cpu.m_pc != initial.m_pc || cpu.m_pad != initial.m_pad ||
                            cpu.m_exit_reason != initial.m_exit_reason || !same_cop0_state(cpu, initial))
                        {
                            return false;
                        }
                        ++controls;
                        ++commits;
                    }
                }
            }
        }
    }
    if (ee::ee_interrupts_enabled(nullptr) || ee::ee_pending_interrupts(nullptr) != 0u ||
        ee::ee_check_interrupts(nullptr, nullptr, 0u, 0u) != 0u ||
        ee::ee_plan_memory_fault(access_kind::TLB_MODIFIED, false, 0u, 0u, 0u, 0u).m_valid)
    {
        return false;
    }
    std::printf("cop0_fault eligibility=%zu irq_entries=%zu irq_refusals=%zu plans=%zu commits=%zu boundary_controls=%zu\n",
        eligibility, interrupt_entries, interrupt_refusals, plans, commits, controls);
    return eligibility == 1048576u && interrupt_entries == 148u && interrupt_refusals == 3948u &&
        plans == 3584u && commits == 112u && controls == 112u;
}
}
