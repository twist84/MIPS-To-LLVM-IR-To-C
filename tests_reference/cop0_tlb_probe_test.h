#pragma once

#include <ee_reference/cop0_tlb_fields.hpp>
#include <algorithm>

namespace
{
bool compare_cop0_tlb_probe()
{
    using probe_kind = ee_reference::e_spec_tlb_probe;
    constexpr std::array<std::uint32_t, 7> probe_masks{0u, 0x6000u, 0x1e000u, 0x7e000u,
        0x1fe000u, 0x7fe000u, 0x1ffe000u};
    constexpr std::uint32_t word = 0x42000008u;
    ee::ee_memory memory(0x2000u);
    std::array<ee_reference::s_spec_tlb_entry, 48> snapshot{};
    std::array<ee_reference::s_spec_tlb_registers, 48> raw_snapshot{};
    std::size_t hits = 0u, misses = 0u, multiples = 0u, controls = 0u;
    for (const auto mask : probe_masks)
    {
        for (unsigned slot = 0u; slot < snapshot.size(); ++slot)
        {
            const unsigned second = (slot + 17u) % 48u;
            for (unsigned globals = 0u; globals < 4u; ++globals)
            {
                for (const bool matching_asid : {false, true})
                {
                    for (const unsigned flags : {0u, 6u})
                    {
                        for (unsigned scenario = 0u; scenario < 3u; ++scenario)
                        {
                            const bool candidate_matches = matching_asid || globals == 3u;
                            const auto query = (scenario == 1u ? 0x80000000u : 0x40000000u) |
                                mask | (matching_asid ? 0x42u : 0x43u);
                            for (unsigned i = 0u; i < snapshot.size(); ++i)
                            {
                                const bool target = i == slot || (scenario == 2u && i == second);
                                const ee_reference::s_spec_tlb_registers raw{
                                    target ? mask : 0u,
                                    target ? 0x40000042u : (0x10000042u + i * 0x2000u),
                                    0x00123450u | flags | (target ? globals & 1u : 0u),
                                    0x00234550u | flags | (target ? (globals >> 1u) & 1u : 0u)};
                                const auto projected = ee_reference::specified_tlb_write_fields(raw);
                                if (!projected || !memory.tlb().write(i, raw.page_mask, raw.entry_hi, raw.entry_lo0, raw.entry_lo1))
                                {
                                    return false;
                                }
                                snapshot[i] = *projected;
                                raw_snapshot[i] = raw;
                            }
                            const auto projection = ee_reference::specified_tlb_probe(snapshot, query);
                            const auto kind = scenario == 1u || !candidate_matches ? probe_kind::miss :
                                scenario == 2u ? probe_kind::multiple : probe_kind::hit;
                            if (projection.kind != kind)
                            {
                                return false;
                            }
                            std::uint32_t index = 0xfeedfaceu;
                            const bool found = memory.tlb().probe(query, &index);
                            const auto first = scenario == 2u ? std::min(slot, second) : slot;
                            const auto expected_index = kind == probe_kind::miss ? 0x80000000u : first;
                            if (found != (kind != probe_kind::miss) || index != (found ? first : 0xfeedfaceu))
                            {
                                return false;
                            }
                            ee::s_ee_cpu_state cpu{};
                            cpu.m_pc = entry_pc;
                            cpu.m_cop0[0] = 0xa5a5a5a5u;
                            cpu.m_cop0[10] = query;
                            cpu.m_cop0[13] = 0x8000u;
                            cpu.m_gpr[3] = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
                            auto expected = cpu;
                            expected.m_cop0[0] = expected_index;
                            memory.write32(entry_pc, word);
                            const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 2u);
                            if (result.m_result != ee::e_ee_ram_result::RETURNED || result.m_instructions != 1u ||
                                result.m_pc != entry_pc + 4u || cpu.m_pc != entry_pc + 4u || result.m_opcode != word ||
                                result.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                                cpu.m_exit_reason != expected.m_exit_reason || !same_cop0_state(cpu, expected))
                            {
                                return false;
                            }
                            if (kind == probe_kind::multiple)
                            {
                                // Reference specifies no Index bits for multiple matches. Record
                                // legacy first-slot policy, not an architectural mismatch or parity.
                                if (projection.index_known_mask != 0u ||
                                    memory.tlb().lookup(query & ~0x1fffu, query & 255u, false).m_status != ee::e_ee_tlb_lookup_status::MULTIPLE_MATCHES)
                                {
                                    return false;
                                }
                                ++multiples;
                            }
                            else
                            {
                                const auto known = kind == probe_kind::hit ? 0xffffffffu : 0xffffffc0u;
                                if (projection.index_known_mask != known ||
                                    ((cpu.m_cop0[0] ^ projection.index_value) & known) != 0u)
                                {
                                    return false;
                                }
                                if (kind == probe_kind::hit)
                                {
                                    ++hits;
                                }
                                else
                                {
                                    ++misses;
                                }
                            }
                            for (unsigned i = 0u; i < snapshot.size(); ++i)
                            {
                                ee::s_ee_tlb_entry stored{};
                                if (!memory.tlb().read(i, &stored) || !stored.m_written)
                                {
                                    return false;
                                }
                                const auto& raw = raw_snapshot[i];
                                if (stored.m_page_mask != raw.page_mask || stored.m_entry_hi != raw.entry_hi ||
                                    stored.m_entry_lo0 != raw.entry_lo0 || stored.m_entry_lo1 != raw.entry_lo1)
                                {
                                    return false;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    const auto unspecified = [&](std::span<const ee_reference::s_spec_tlb_entry> entries, std::uint32_t query)
    {
        const auto projected = ee_reference::specified_tlb_probe(entries, query);
        if (projected.kind != probe_kind::unspecified || projected.index_known_mask != 0u)
        {
            return false;
        }
        ++controls;
        return true;
    };
    if (!unspecified(std::span{snapshot}.first(47u), 0u) || !unspecified(snapshot, 0x100u))
    {
        return false;
    }
    auto malformed = snapshot;
    malformed[47].mask = 1u;
    if (!unspecified(malformed, 0u))
    {
        return false;
    }
    malformed = snapshot;
    malformed[47].entry_lo0 |= 0x80000000u;
    if (!unspecified(malformed, 0u) || memory.tlb().probe(0u, nullptr))
    {
        return false;
    }
    std::printf("cop0_tlb_probe hits=%zu misses=%zu multiple_policy=%zu unspecified_controls=%zu null_guard=1\n",
        hits, misses, multiples, controls);
    return hits == 3360u && misses == 9408u && multiples == 3360u && controls == 4u;
}
}
