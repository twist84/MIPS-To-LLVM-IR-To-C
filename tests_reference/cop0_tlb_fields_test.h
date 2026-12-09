#pragma once

#include "cop0_tlb_corpus.h"
#include <ee_reference/cop0_tlb_fields.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop0_tlb_fields()
{
    constexpr std::array<std::uint32_t, 7> tlb_masks{0u, 0x6000u, 0x1e000u, 0x7e000u,
        0x1fe000u, 0x7fe000u, 0x1ffe000u};
    constexpr std::array<unsigned, 3> tlb_modes{2u, 3u, 7u};
    ee::ee_memory memory(0x2000u);
    std::size_t pairs = 0u, projection_matches = 0u, vpn_differences = 0u, global_differences = 0u;
    std::size_t both_differences = 0u, rejected = 0u, native_absent = 0u;
    const auto execute = [&](ee::s_ee_cpu_state& cpu, std::uint32_t word, const ee::s_ee_cpu_state& expected,
        ee::e_ee_ram_result status, unsigned writes)
    {
        cpu.m_pc = entry_pc;
        memory.write32(entry_pc, word);
        const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 2u);
        const bool retired = status == ee::e_ee_ram_result::RETURNED;
        const auto pc = entry_pc + (retired ? 4u : 0u);
        return result.m_result == status && result.m_instructions == (retired ? 1u : 0u) &&
            result.m_pc == pc && cpu.m_pc == pc && result.m_opcode == word && result.m_tlb_writes == writes &&
            memory.read32(entry_pc) == word && cpu.m_exit_reason == expected.m_exit_reason && same_cop0_state(cpu, expected);
    };
    for (const auto word : cop0_tlb_corpus::words)
    {
        if (ee::decode(entry_pc, word).valid != ee::e_ee_valid::UNSUPPORTED)
        {
            return false;
        }
    }
    // Unwritten read must fail before any slot is initialized.
    ee::s_ee_cpu_state guard{};
    guard.m_cop0[0] = 0u;
    const auto unwritten = guard;
    if (!execute(guard, 0x42000001u, unwritten, ee::e_ee_ram_result::INVALID_TLB_STATE, 0u))
    {
        return false;
    }
    ++rejected;
    for (const auto mask : tlb_masks)
    {
        for (const auto mode : tlb_modes)
        {
            for (unsigned globals = 0u; globals < 4u; ++globals)
            {
                for (const bool ignored_vpn : {false, true})
                {
                    for (const unsigned slot : {0u, 23u, 47u})
                    {
                        const ee_reference::s_spec_tlb_registers raw{mask,
                            0x40000042u | (ignored_vpn ? mask : 0u),
                            0x00123440u | (mode << 3u) | 6u | (globals & 1u),
                            0x00234540u | (mode << 3u) | 2u | ((globals >> 1u) & 1u)};
                        const auto projected = ee_reference::specified_tlb_write_fields(raw);
                        const auto canonical = projected ? ee_reference::specified_tlb_read_fields(*projected) : std::nullopt;
                        if (!canonical || canonical->page_mask != mask)
                        {
                            return false;
                        }
                        ee::s_ee_cpu_state cpu{};
                        cpu.m_cop0[0] = slot;
                        cpu.m_cop0[5] = raw.page_mask;
                        cpu.m_cop0[10] = raw.entry_hi;
                        cpu.m_cop0[2] = raw.entry_lo0;
                        cpu.m_cop0[3] = raw.entry_lo1;
                        cpu.m_cop0[12] = 0x12345678u;
                        cpu.m_gpr[3] = {0x123456789abcdef0ULL, 0xabcdef0123456789ULL};
                        const auto initial = cpu;
                        if (!execute(cpu, 0x42000002u, initial, ee::e_ee_ram_result::RETURNED, 1u))
                        {
                            return false;
                        }
                        ee::s_ee_tlb_entry stored{};
                        if (!memory.tlb().read(slot, &stored) || !stored.m_written || stored.m_page_mask != raw.page_mask ||
                            stored.m_entry_hi != raw.entry_hi || stored.m_entry_lo0 != raw.entry_lo0 || stored.m_entry_lo1 != raw.entry_lo1)
                        {
                            return false;
                        }
                        cpu.m_cop0[5] = 0xffffffffu;
                        cpu.m_cop0[10] = 0xffffffffu;
                        cpu.m_cop0[2] = 0xffffffffu;
                        cpu.m_cop0[3] = 0xffffffffu;
                        auto expected = initial;
                        expected.m_cop0[5] = canonical->page_mask;
                        expected.m_cop0[10] = canonical->entry_hi;
                        expected.m_cop0[2] = canonical->entry_lo0;
                        expected.m_cop0[3] = canonical->entry_lo1;
                        if (!execute(cpu, 0x42000001u, expected, ee::e_ee_ram_result::RETURNED, 0u))
                        {
                            return false;
                        }
                        const bool vpn = cpu.m_cop0[10] != canonical->entry_hi;
                        const bool global = cpu.m_cop0[2] != canonical->entry_lo0 || cpu.m_cop0[3] != canonical->entry_lo1;
                        if (vpn || global)
                        {
                            return false;
                        }
                        vpn_differences += vpn ? 1u : 0u;
                        global_differences += global ? 1u : 0u;
                        both_differences += vpn && global ? 1u : 0u;
                        projection_matches += !vpn && !global ? 1u : 0u;
                        ++pairs;
                    }
                }
            }
        }
    }
    ee::s_ee_tlb_entry retained{};
    if (!memory.tlb().read(0u, &retained))
    {
        return false;
    }
    for (const auto word : {0x42000001u, 0x42000002u, 0x42000006u})
    {
        ee::s_ee_cpu_state cpu{};
        cpu.m_cop0[0] = 48u;
        const auto initial = cpu;
        const auto status = word == 0x42000006u ? ee::e_ee_ram_result::UNSUPPORTED : ee::e_ee_ram_result::INVALID_TLB_STATE;
        if (!execute(cpu, word, initial, status, 0u))
        {
            return false;
        }
        ++rejected;
    }
    guard = {};
    guard.m_cop0[5] = 0x2000u;
    const auto invalid_mask = guard;
    if (ee_reference::specified_tlb_write_fields({0x2000u, 0u, 0x10u, 0x10u}) ||
        !execute(guard, 0x42000002u, invalid_mask, ee::e_ee_ram_result::INVALID_TLB_STATE, 0u))
    {
        return false;
    }
    ++rejected;
    ee::s_ee_tlb_entry after{};
    if (!memory.tlb().read(0u, &after) || after.m_page_mask != retained.m_page_mask ||
        after.m_entry_hi != retained.m_entry_hi || after.m_entry_lo0 != retained.m_entry_lo0 || after.m_entry_lo1 != retained.m_entry_lo1)
    {
        return false;
    }
#ifdef EE_REFERENCE_NATIVE_SCALAR
    // The production decoder refuses these selectors, so no native entry exists.
    for (const auto word : cop0_tlb_corpus::words)
    {
        if (scalar_native::find(word) != nullptr)
        {
            return false;
        }
        ++native_absent;
    }
#endif
    std::printf("cop0_tlb_fields pairs=%zu projection_matches=%zu vpn_differences=%zu global_differences=%zu both=%zu refusals=%zu native_absent=%zu\n",
        pairs, projection_matches, vpn_differences, global_differences, both_differences, rejected, native_absent);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    if (native_absent != 4u)
    {
        return false;
    }
#endif
    return pairs == 504u && projection_matches == 504u && vpn_differences == 0u && global_differences == 0u && both_differences == 0u && rejected == 5u;
}
}
