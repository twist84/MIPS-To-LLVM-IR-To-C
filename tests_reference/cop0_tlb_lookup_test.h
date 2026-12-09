#pragma once

#include <ee_reference/cop0_tlb_fields.hpp>

namespace
{
bool compare_cop0_tlb_lookup()
{
    using ref_result = ee_reference::e_spec_tlb_result;
    using actual_result = ee::e_ee_tlb_lookup_status;
    constexpr std::array<std::uint32_t, 7> lookup_masks{0u, 0x6000u, 0x1e000u, 0x7e000u,
        0x1fe000u, 0x7fe000u, 0x1ffe000u};
    std::size_t translated = 0u, refill = 0u, invalid = 0u, modified = 0u;
    std::size_t multiple = 0u, cache_policy = 0u, controls = 0u;
    for (const auto mask : lookup_masks)
    {
        const auto page = (mask + 0x2000u) / 2u;
        for (const unsigned mode : {2u, 3u, 7u})
        {
            for (const unsigned flags0 : {0u, 2u, 4u, 6u})
            {
                for (const unsigned flags1 : {0u, 2u, 4u, 6u})
                {
                    for (unsigned globals = 0u; globals < 4u; ++globals)
                    {
                        const ee_reference::s_spec_tlb_registers raw{mask, 0x40000042u | mask,
                            0x00123440u | (mode << 3u) | flags0 | (globals & 1u),
                            0x00234540u | (mode << 3u) | flags1 | ((globals >> 1u) & 1u)};
                        const auto projected = ee_reference::specified_tlb_write_fields(raw);
                        ee::c_ee_tlb table{};
                        if (!projected || !table.write(0u, raw.page_mask, raw.entry_hi, raw.entry_lo0, raw.entry_lo1))
                        {
                            return false;
                        }
                        const std::array entries{*projected};
                        for (const std::uint8_t asid : {std::uint8_t{0x42}, std::uint8_t{0x43}})
                        {
                            for (const bool odd : {false, true})
                            {
                                for (const auto offset : {0u, page / 2u, page - 1u})
                                {
                                    for (const bool store : {false, true})
                                    {
                                        const auto address = 0x40000000u + (odd ? page : 0u) + offset;
                                        const auto reference = ee_reference::specified_ordinary_tlb_lookup(entries, address, asid, store);
                                        const auto actual = table.lookup(address, asid, store);
                                        const auto flags = odd ? flags1 : flags0;
                                        const auto expected = asid != 0x42u && globals != 3u ? ref_result::refill :
                                            (flags & 2u) == 0u ? ref_result::invalid :
                                            store && (flags & 4u) == 0u ? ref_result::modified : ref_result::translated;
                                        if (reference.kind != expected)
                                        {
                                            return false;
                                        }
                                        std::uint32_t physical = 0xfeedfaceu;
                                        const bool legacy = table.translate(address, asid, store, &physical);
                                        if (expected == ref_result::refill)
                                        {
                                            if (actual.m_status != actual_result::NO_MATCH || reference.entry ||
                                                actual.m_entry_index != 0xffffffffu || legacy || physical != 0xfeedfaceu)
                                            {
                                                return false;
                                            }
                                            ++refill;
                                            continue;
                                        }
                                        if (!reference.entry || *reference.entry != 0u || actual.m_entry_index != 0u ||
                                            actual.m_page_size != page || actual.m_odd_page != odd || actual.m_cache_mode != mode)
                                        {
                                            return false;
                                        }
                                        if (expected == ref_result::translated)
                                        {
                                            if (actual.m_status != actual_result::TRANSLATED || !reference.physical ||
                                                !reference.cache_mode || *reference.cache_mode != mode ||
                                                actual.m_physical_address != *reference.physical || !legacy || physical != *reference.physical)
                                            {
                                                return false;
                                            }
                                            ++translated;
                                        }
                                        else
                                        {
                                            if (reference.physical || legacy || physical != 0xfeedfaceu ||
                                                actual.m_status != (expected == ref_result::invalid ? actual_result::PAGE_INVALID : actual_result::PAGE_NOT_DIRTY))
                                            {
                                                return false;
                                            }
                                            if (expected == ref_result::invalid)
                                            {
                                                ++invalid;
                                            }
                                            else
                                            {
                                                ++modified;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // Overlap: detailed lookup refuses, legacy translate chooses first.
    for (const auto mask : lookup_masks)
    {
        const ee_reference::s_spec_tlb_entry first{0x40000042u, 0x00123456u, 0x00234556u, mask >> 13u};
        const ee_reference::s_spec_tlb_entry second{0x40000042u, 0x00345656u, 0x00456756u, mask >> 13u};
        const std::array entries{first, second};
        ee::c_ee_tlb table{};
        if (!table.write(0u, mask, first.entry_hi, first.entry_lo0, first.entry_lo1) ||
            !table.write(47u, mask, second.entry_hi, second.entry_lo0, second.entry_lo1))
        {
            return false;
        }
        const auto page = (mask + 0x2000u) / 2u;
        for (const auto address : {0x40000000u, 0x40000000u + page})
        {
            for (const bool store : {false, true})
            {
                const auto reference = ee_reference::specified_ordinary_tlb_lookup(entries, address, 0x42u, store);
                const auto single = ee_reference::specified_ordinary_tlb_lookup(std::span{entries}.first(1u), address, 0x42u, store);
                std::uint32_t physical = 0u;
                if (reference.kind != ref_result::multiple || table.lookup(address, 0x42u, store).m_status != actual_result::MULTIPLE_MATCHES ||
                    !single.physical || !table.translate(address, 0x42u, store, &physical) || physical != *single.physical)
                {
                    return false;
                }
                ++multiple;
            }
        }
    }
    // Reserved cache modes: reference unspecified; detailed lookup refuses,
    // legacy translate ignores cache attributes. No architectural result asserted.
    for (const unsigned mode : {0u, 1u, 4u, 5u, 6u})
    {
        const ee_reference::s_spec_tlb_entry entry{0x40000042u, 0x00123446u | (mode << 3u), 0x00234546u | (mode << 3u), 0u};
        const std::array entries{entry};
        ee::c_ee_tlb table{};
        if (!table.write(0u, 0u, entry.entry_hi, entry.entry_lo0, entry.entry_lo1))
        {
            return false;
        }
        for (const auto address : {0x40000000u, 0x40001000u})
        {
            for (const bool store : {false, true})
            {
                const auto reference = ee_reference::specified_ordinary_tlb_lookup(entries, address, 0x42u, store);
                std::uint32_t physical = 0u;
                const auto lo = (address & 0x1000u) != 0u ? entry.entry_lo1 : entry.entry_lo0;
                if (reference.kind != ref_result::unspecified || table.lookup(address, 0x42u, store).m_status != actual_result::RESERVED_CACHE_MODE ||
                    !table.translate(address, 0x42u, store, &physical) || physical != (((lo & 0x03ffffc0u) << 6u) & ~0xfffu))
                {
                    return false;
                }
                ++cache_policy;
            }
        }
    }
    ee::c_ee_tlb empty{};
    std::uint32_t untouched = 0xfeedfaceu;
    if (empty.lookup(0u, 0u, false).m_status != actual_result::NO_MATCH ||
        empty.translate(0u, 0u, false, &untouched) || untouched != 0xfeedfaceu)
    {
        return false;
    }
    ++controls;
    if (empty.translate(0u, 0u, false, nullptr))
    {
        return false;
    }
    ++controls;
    std::printf("cop0_tlb_lookup translated=%zu refill=%zu invalid=%zu modified=%zu multiple_policy=%zu cache_policy=%zu controls=%zu\n",
        translated, refill, invalid, modified, multiple, cache_policy, controls);
    return translated == 7560u && refill == 12096u && invalid == 10080u && modified == 2520u &&
        multiple == 28u && cache_policy == 20u && controls == 2u;
}
}
