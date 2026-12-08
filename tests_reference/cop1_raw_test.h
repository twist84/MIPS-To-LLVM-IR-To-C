#pragma once

#include "cop1_raw_corpus.h"
#include <ee_reference/cop1_execution.hpp>
#include "ee_decoder.h"

namespace
{
bool compare_cop1_raw(ee::ee_memory& memory)
{
    using local_status = ee_reference::e_cop1_local_status;
    constexpr std::array<std::uint32_t, 16> operands{
        0u, 0x80000000u, 1u, 0x80000001u, 0x007fffffu, 0x807fffffu,
        0x00800000u, 0x80800000u, 0x3f800000u, 0xbf800000u,
        0x40000000u, 0xc0000000u, 0x7f800000u, 0xff800000u, 0x7fffffffu, 0xffffffffu
    };
    // First four are canonical architectural readback values; the last two
    // intentionally exercise noncanonical backing storage, not CTC1 inputs.
    constexpr std::array<std::uint32_t, 6> flag_words{
        0x01000001u, 0x01800001u, 0x0103c079u, 0x0183c079u, 0u, 0xffffffffu
    };
    std::uint64_t seed = 0x4c81f6219bb74a35ULL;
    std::size_t words = 0u, unary_cases = 0u, minmax_cases = 0u, compare_cases = 0u;
    std::size_t raw_storage_cases = 0u, refusals = 0u, controls = 0u;
    std::size_t native_canonical = 0u, native_storage = 0u;
    const bool ok = cop1_raw_corpus::visit([&](unsigned funct, const auto& regs, std::uint32_t word)
    {
        const bool unary = cop1_raw_corpus::is_unary(funct);
        const bool comparison = cop1_raw_corpus::is_compare(funct);
        if (ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID)
        {
            return false;
        }
        ++words;
        ee_reference::s_cop1_local_state disabled{};
        const auto disabled_before = disabled;
        const auto unavailable = ee_reference::retire_cop1_candidate(disabled, word, false);
        if (unavailable.status != local_status::unusable || unavailable.gpr || unavailable.branch ||
            disabled != disabled_before)
        {
            return false;
        }
        ++controls;
        if (comparison)
        {
            const auto reserved = word | (1u << 6u);
            const auto rejected = ee_reference::retire_cop1_candidate(disabled, reserved, true);
            if (rejected.status != local_status::invalid_fields || rejected.gpr || rejected.branch ||
                disabled != disabled_before ||
                ee::decode(entry_pc, reserved).valid != ee::e_ee_valid::UNSUPPORTED)
            {
                return false;
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            if (scalar_native::find(reserved) != nullptr)
            {
                return false;
            }
#endif
            ++controls;
        }
        for (const auto a : operands)
        {
            for (const auto b : operands)
            {
                if ((unary && b != operands.front()) || (!unary && regs.fs == regs.ft && a != b))
                {
                    continue;
                }
                for (std::size_t flag_index = 0u; flag_index < flag_words.size(); ++flag_index)
                {
                    ee::s_ee_cpu_state initial{};
                    initial.m_pc = entry_pc;
                    initial.m_cop0[12] = 0x20000000u;
                    initial.m_cop0[4] = 0x12345670u;
                    initial.m_cop0[14] = 0x00123400u;
                    initial.m_fcsr = flag_words[flag_index];
                    initial.m_fpu_acc = 0x7fffffffu;
                    initial.m_fpu_acc_overflow = static_cast<std::uint32_t>(flag_index & 1u);
                    initial.m_hi = next_value(seed);
                    initial.m_lo = next_value(seed);
                    initial.m_hi1 = next_value(seed);
                    initial.m_lo1 = next_value(seed);
                    initial.m_sa = static_cast<std::uint32_t>(next_value(seed)) & 127u;
                    for (unsigned reg = 0u; reg < 32u; ++reg)
                    {
                        initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
                        initial.m_fpr[reg] = next_value(seed);
                    }
                    initial.m_gpr[0] = {};
                    initial.m_fpr[regs.fs] = (initial.m_fpr[regs.fs] & 0xffffffff00000000ULL) | a;
                    if (!unary && regs.ft != regs.fs)
                    {
                        initial.m_fpr[regs.ft] = (initial.m_fpr[regs.ft] & 0xffffffff00000000ULL) | b;
                    }
                    ee_reference::s_cop1_local_state reference{};
                    reference.revision = 0x30u;
                    reference.acc = initial.m_fpu_acc;
                    reference.acc_overflow = initial.m_fpu_acc_overflow != 0u;
                    reference.fcr31 = initial.m_fcsr;
                    for (unsigned reg = 0u; reg < 32u; ++reg)
                    {
                        reference.fpr[reg] = static_cast<std::uint32_t>(initial.m_fpr[reg]);
                    }
                    const auto prior = reference;
                    const auto retired = ee_reference::retire_cop1_candidate(reference, word, true);
                    if (retired.status != local_status::completed || retired.gpr || retired.branch ||
                        reference.acc != prior.acc || reference.acc_overflow != prior.acc_overflow ||
                        reference.revision != prior.revision)
                    {
                        return false;
                    }
                    auto expected = initial;
                    for (unsigned reg = 0u; reg < 32u; ++reg)
                    {
                        if (!comparison && reg == regs.fd)
                        {
                            // The production backing slot zero-extends the architectural word.
                            expected.m_fpr[reg] = reference.fpr[reg];
                        }
                        else if (reference.fpr[reg] != prior.fpr[reg])
                        {
                            return false;
                        }
                    }
                    // Reference returns normalized FCR31. Production lowering
                    // instead updates selected raw backing bits, preserving
                    // reserved bits. Do not count noncanonical storage as raw
                    // reference agreement; compare its readback and policy separately.
                    auto raw_flags = initial.m_fcsr;
                    if (comparison)
                    {
                        raw_flags = (raw_flags & ~0x00800000u) | (reference.fcr31 & 0x00800000u);
                    }
                    else if (funct != 6u)
                    {
                        raw_flags &= ~0x0000c000u;
                    }
                    const bool storage_difference = flag_index >= 4u;
                    if (ee_reference::specified_fcr31_readback(raw_flags) != reference.fcr31 ||
                        (raw_flags != reference.fcr31) != storage_difference)
                    {
                        return false;
                    }
                    expected.m_fcsr = storage_difference ? raw_flags : reference.fcr31;
                    if (ee_reference::specified_fcr31_readback(expected.m_fcsr) != reference.fcr31)
                    {
                        return false;
                    }
                    auto cpu = initial;
                    memory.write32(entry_pc, word);
                    const auto execution = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 2u);
                    if (execution.m_result != ee::e_ee_ram_result::UNSUPPORTED || execution.m_instructions != 0u ||
                        execution.m_pc != entry_pc || cpu.m_pc != entry_pc || execution.m_opcode != word ||
                        execution.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                        cpu.m_exit_reason != initial.m_exit_reason || !same_cop1_storage(cpu, initial))
                    {
                        std::fprintf(stderr, "COP1 raw callback refusal mismatch %08x\n", static_cast<unsigned>(word));
                        return false;
                    }
                    ++refusals;
#ifdef EE_REFERENCE_NATIVE_SCALAR
                    cpu = initial;
                    const auto function = scalar_native::find(word);
                    constexpr auto dispatch = static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH);
                    if (function == nullptr || function(&cpu, nullptr) != dispatch ||
                        cpu.m_pc != entry_pc + 4u || cpu.m_exit_reason != dispatch ||
                        !same_cop1_storage(cpu, expected) ||
                        ee_reference::specified_fcr31_readback(cpu.m_fcsr) != reference.fcr31)
                    {
                        std::fprintf(stderr, "COP1 raw mismatch word=%08x a=%08x b=%08x prior=%08x actual_fd=%08x reference_fd=%08x actual_fcsr=%08x reference_fcr31=%08x expected_storage=%08x\n",
                            static_cast<unsigned>(word), static_cast<unsigned>(a), static_cast<unsigned>(b),
                            static_cast<unsigned>(initial.m_fcsr), static_cast<unsigned>(cpu.m_fpr[regs.fd]),
                            static_cast<unsigned>(reference.fpr[regs.fd]), static_cast<unsigned>(cpu.m_fcsr),
                            static_cast<unsigned>(reference.fcr31), static_cast<unsigned>(expected.m_fcsr));
                        return false;
                    }
                    if (storage_difference)
                    {
                        ++native_storage;
                    }
                    else
                    {
                        ++native_canonical;
                    }
#endif
                    if (storage_difference)
                    {
                        ++raw_storage_cases;
                    }
                    else if (unary)
                    {
                        ++unary_cases;
                    }
                    else if (comparison)
                    {
                        ++compare_cases;
                    }
                    else
                    {
                        ++minmax_cases;
                    }
                }
            }
        }
        return true;
    });
    std::printf("cop1_raw words=%zu unary=%zu minmax=%zu compare=%zu noncanonical_storage=%zu callback_refusals=%zu controls=%zu native_canonical=%zu native_storage=%zu\n",
        words, unary_cases, minmax_cases, compare_cases, raw_storage_cases, refusals, controls,
        native_canonical, native_storage);
#ifdef EE_REFERENCE_NATIVE_SCALAR
    constexpr std::size_t expected_native_canonical = 23680u, expected_native_storage = 11840u;
#else
    constexpr std::size_t expected_native_canonical = 0u, expected_native_storage = 0u;
#endif
    return ok && words == 40u && unary_cases == 768u && minmax_cases == 10368u &&
        compare_cases == 12544u && raw_storage_cases == 11840u && refusals == 35520u &&
        controls == 56u && native_canonical == expected_native_canonical &&
        native_storage == expected_native_storage;
}
}
