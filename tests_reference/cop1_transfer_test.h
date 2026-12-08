#pragma once

#include "cop1_transfer_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool same_cop1_storage(const ee::s_ee_cpu_state& a, const ee::s_ee_cpu_state& b)
{
    for (unsigned reg = 0u; reg < 32u; ++reg)
    {
        if (a.m_fpr[reg] != b.m_fpr[reg])
        {
            return false;
        }
    }
    return same_cop0_state(a, b) && a.m_fcsr == b.m_fcsr && a.m_fpu_acc == b.m_fpu_acc &&
        a.m_fpu_acc_overflow == b.m_fpu_acc_overflow;
}

bool compare_cop1_transfers(ee::ee_memory& memory)
{
    using local_status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 16> transfer_values{0u, 1u, 0x80000000u, 0x807fffffu,
        0x00800000u, 0x3f800000u, 0xbf800000u, 0x7f800000u, 0xff800000u, 0x7fffffffu,
        0xffffffffu, 0x0083c078u, 0x01000001u, 0x55555555u, 0xaaaaaaaau, 0x12345678u};
    std::uint64_t seed = 0x13456789abcdef21ULL;
    std::size_t words = 0u, canonical_cases = 0u, alias_cases = 0u, readonly_cases = 0u;
    std::size_t unsupported_cases = 0u, refusals = 0u, controls = 0u;
    const bool ok = cop1_transfer_corpus::visit([&](unsigned format, unsigned fs, unsigned rt, std::uint32_t word)
    {
        const bool admitted = cop1_transfer_corpus::admitted(format, fs);
        const bool canonical = format == 0u || format == 4u || (format == 2u && (fs == 0u || fs == 31u)) || (format == 6u && fs == 31u);
        if (ee::decode(entry_pc, word).valid != (admitted ? ee::e_ee_valid::VALID : ee::e_ee_valid::UNSUPPORTED))
        {
            return false;
        }
        ++words;
        for (const auto value : transfer_values)
        {
            ee::s_ee_cpu_state initial{};
            ee_reference::s_cop1_local_state reference{};
            reference.revision = 0x30u;
            reference.acc_overflow = true;
            initial.m_pc = entry_pc;
            initial.m_cop0[12] = 0x20000000u;
            initial.m_fcsr = value;
            initial.m_fpu_acc = 0x7fffffffu;
            initial.m_fpu_acc_overflow = 1u;
            initial.m_hi = next_value(seed);
            initial.m_lo = next_value(seed);
            initial.m_hi1 = next_value(seed);
            initial.m_lo1 = next_value(seed);
            initial.m_sa = static_cast<std::uint32_t>(next_value(seed)) & 127u;
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
                initial.m_fpr[reg] = next_value(seed);
                reference.fpr[reg] = static_cast<std::uint32_t>(initial.m_fpr[reg]);
            }
            initial.m_gpr[0] = {};
            if (rt != 0u)
            {
                initial.m_gpr[rt].m_lo = 0xdeadbeef00000000ULL | value;
            }
            initial.m_fpr[fs] = (initial.m_fpr[fs] & 0xffffffff00000000ULL) | value;
            reference.fpr[fs] = value;
            reference.acc = initial.m_fpu_acc;
            reference.fcr31 = initial.m_fcsr;
            const auto before = reference;
            const auto projected = ee_reference::retire_cop1_candidate(reference, word, true, initial.m_gpr[rt].m_lo);
            auto expected = initial;
            if (canonical)
            {
                if (projected.status != local_status::completed || projected.branch)
                {
                    return false;
                }
                if (projected.gpr)
                {
                    if (projected.gpr->index != rt || rt == 0u)
                    {
                        return false;
                    }
                    expected.m_gpr[rt].m_lo = projected.gpr->low64;
                }
                else if ((format == 0u || format == 2u) && rt != 0u)
                {
                    return false;
                }
                if (format == 4u)
                {
                    // Production backing slot zero-extends the architectural word.
                    expected.m_fpr[fs] = reference.fpr[fs];
                }
                for (unsigned reg = 0u; reg < 32u; ++reg)
                {
                    if (static_cast<std::uint32_t>(expected.m_fpr[reg]) != reference.fpr[reg])
                    {
                        return false;
                    }
                }
                expected.m_fcsr = reference.fcr31;
                if (reference.acc != initial.m_fpu_acc || reference.acc_overflow != before.acc_overflow)
                {
                    return false;
                }
                ++canonical_cases;
            }
            else
            {
                if (projected.status != local_status::invalid_fields || reference != before || projected.gpr || projected.branch)
                {
                    return false;
                }
                if (format == 2u)
                {
                    if (rt != 0u)
                    {
                        expected.m_gpr[rt].m_lo = fs < 16u ? ee_reference::specified_fcr0(0x30u) :
                            ee_reference::specified_fcr31_readback(initial.m_fcsr);
                    }
                    ++alias_cases;
                }
                else if (admitted)
                {
                    ++readonly_cases;
                }
                else
                {
                    ++unsupported_cases;
                }
            }
            auto cpu = initial;
            memory.write32(entry_pc, word);
            const auto execution = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 2u);
            if (execution.m_result != ee::e_ee_ram_result::UNSUPPORTED || execution.m_instructions != 0u ||
                execution.m_pc != entry_pc || cpu.m_pc != entry_pc || execution.m_opcode != word ||
                execution.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                cpu.m_exit_reason != initial.m_exit_reason || !same_cop1_storage(cpu, initial))
            {
                return false;
            }
            ++refusals;
#ifdef EE_REFERENCE_NATIVE_SCALAR
            const auto function = scalar_native::find(word);
            if (admitted)
            {
                cpu = initial;
                constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                if (function == nullptr || function(&cpu, nullptr) != dispatch || cpu.m_pc != entry_pc + 4u ||
                    cpu.m_exit_reason != dispatch || !same_cop1_storage(cpu, expected))
                {
                    std::fprintf(stderr, "COP1 transfer mismatch %08x\n", static_cast<unsigned>(word));
                    return false;
                }
            }
            else if (function != nullptr)
            {
                return false;
            }
#endif
        }
        return true;
    });
    if (!ok)
    {
        return false;
    }
    for (const unsigned format : {0u, 2u, 4u, 6u})
    {
        const auto word = 0x44000000u | (format << 21u) | (3u << 16u) | (31u << 11u);
        ee_reference::s_cop1_local_state state{};
        const auto prior = state;
        if (ee_reference::retire_cop1_candidate(state, word | 1u, true, 0u).status != local_status::invalid_fields ||
            ee::decode(entry_pc, word | 1u).valid != ee::e_ee_valid::INVALID || state != prior ||
            ee_reference::retire_cop1_candidate(state, word, false, 0u).status != local_status::unusable || state != prior)
        {
            return false;
        }
        controls += 2u;
        if (format == 4u || format == 6u)
        {
            if (ee_reference::retire_cop1_candidate(state, word, true).status != local_status::need_gpr || state != prior)
            {
                return false;
            }
            ++controls;
        }
    }
    std::printf("cop1_transfer words=%zu canonical=%zu read_alias=%zu readonly=%zu unsupported=%zu callback_refusals=%zu controls=%zu\n",
        words, canonical_cases, alias_cases, readonly_cases, unsupported_cases, refusals, controls);
    return words == 210u && canonical_cases == 432u && alias_cases == 1440u && readonly_cases == 48u &&
        unsupported_cases == 1440u && refusals == 3360u && controls == 10u;
}
}
