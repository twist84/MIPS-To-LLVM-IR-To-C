#pragma once

#include "hilo_corpus.h"
#include <ee_reference/primary_constraints.hpp>

namespace
{
std::int64_t signed_word(std::uint32_t word)
{
    return static_cast<std::int64_t>(word) - ((word & 0x80000000u) != 0u ? 0x100000000LL : 0LL);
}

bool same_hilo_state(const ee::s_ee_cpu_state& a, const ee::s_ee_cpu_state& b)
{
    for (unsigned reg = 0u; reg < 32u; ++reg)
    {
        if (a.m_gpr[reg].m_lo != b.m_gpr[reg].m_lo || a.m_gpr[reg].m_hi != b.m_gpr[reg].m_hi)
        {
            return false;
        }
    }
    return a.m_hi == b.m_hi && a.m_lo == b.m_lo && a.m_hi1 == b.m_hi1 && a.m_lo1 == b.m_lo1 && a.m_sa == b.m_sa;
}

bool compare_hilo(ee::ee_memory& memory)
{
    std::size_t words = 0u, multiply = 0u, divide = 0u, zero = 0u, overflow = 0u;
    std::uint64_t seed = 0x3c7502bf60d84f91ULL;
    const bool ok = hilo_corpus::visit([&](const auto& op, const auto& regs, std::uint32_t word)
    {
        const auto decoded = ee_reference::decode_ee(word);
        if (!decoded.instruction || decoded.status != ee_reference::e_selector_status::recognized ||
            decoded.instruction->name != op.name || ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID ||
            ee_reference::specified_encoding_fields(*decoded.instruction, word) != ee_reference::e_spec_constraint::matches)
        {
            std::fprintf(stderr, "HI/LO decode mismatch %08x\n", static_cast<unsigned>(word));
            return false;
        }
        ++words;
        const auto compare = [&](std::uint64_t a, std::uint64_t b) -> bool
        {
            ee::s_ee_cpu_state initial{};
            ee_reference::s_integer_local_state reference{};
            for (unsigned reg = 1u; reg < 32u; ++reg)
            {
                initial.m_gpr[reg] = {next_value(seed), next_value(seed)};
            }
            if (regs.rs != 0u)
            {
                initial.m_gpr[regs.rs].m_lo = a;
            }
            if (regs.rt != 0u && regs.rt != regs.rs)
            {
                initial.m_gpr[regs.rt].m_lo = b;
            }
            initial.m_hi = 0x1122334455667788ULL;
            initial.m_lo = 0x99aabbccddeeff00ULL;
            initial.m_hi1 = 0x0123456789abcdefULL;
            initial.m_lo1 = 0xfedcba9876543210ULL;
            initial.m_sa = 63u;
            initial.m_pc = entry_pc;
            for (unsigned reg = 0u; reg < 32u; ++reg)
            {
                reference.gpr[reg] = {initial.m_gpr[reg].m_lo, initial.m_gpr[reg].m_hi};
            }
            const auto before = reference.gpr;
            if (ee_reference::retire_integer_candidate(reference, word) != ee_reference::e_integer_local_status::unsupported ||
                reference.gpr != before)
            {
                return false;
            }
            auto cpu = initial;
            memory.write32(entry_pc, word);
            const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 1u);
            if (result.m_result != ee::e_ee_ram_result::UNSUPPORTED || result.m_instructions != 0u ||
                result.m_pc != entry_pc || cpu.m_pc != entry_pc || result.m_opcode != word ||
                result.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
                !same_hilo_state(cpu, initial) || cpu.m_exit_reason != initial.m_exit_reason)
            {
                return false;
            }
            const auto lhs = static_cast<std::uint32_t>(initial.m_gpr[regs.rs].m_lo);
            const auto rhs = static_cast<std::uint32_t>(initial.m_gpr[regs.rt].m_lo);
            auto expected = initial;
            std::uint32_t hi = 0u, lo = 0u;
            if (!op.divide)
            {
                const auto product = op.unsigned_operands ? std::uint64_t{lhs} * rhs :
                    static_cast<std::uint64_t>(signed_word(lhs) * signed_word(rhs));
                lo = static_cast<std::uint32_t>(product);
                hi = static_cast<std::uint32_t>(product >> 32u);
                if (regs.rd != 0u)
                {
                    expected.m_gpr[regs.rd].m_lo = static_cast<std::uint64_t>(signed_word(lo));
                }
                ++multiply;
            }
            else if (rhs == 0u)
            {
                // Observed implementation policy, not an architectural requirement.
                hi = lhs;
                lo = !op.unsigned_operands && signed_word(lhs) < 0 ? 1u : 0xffffffffu;
                ++zero;
            }
            else if (op.unsigned_operands)
            {
                lo = lhs / rhs;
                hi = lhs % rhs;
                ++divide;
            }
            else
            {
                // Widen before division, including INT32_MIN / -1.
                const auto dividend = signed_word(lhs), divisor = signed_word(rhs);
                const auto quotient = dividend / divisor;
                lo = static_cast<std::uint32_t>(quotient);
                hi = static_cast<std::uint32_t>(dividend - quotient * divisor);
                if (lhs == 0x80000000u && rhs == 0xffffffffu)
                {
                    ++overflow;
                }
                else
                {
                    ++divide;
                }
            }
            (op.bank1 ? expected.m_hi1 : expected.m_hi) = static_cast<std::uint64_t>(signed_word(hi));
            (op.bank1 ? expected.m_lo1 : expected.m_lo) = static_cast<std::uint64_t>(signed_word(lo));
#ifdef EE_REFERENCE_NATIVE_SCALAR
            cpu = initial;
            const auto function = scalar_native::find(word);
            if (function == nullptr || function(&cpu, nullptr) != 3u || cpu.m_pc != entry_pc + 4u ||
                cpu.m_exit_reason != 3u || !same_hilo_state(cpu, expected))
            {
                std::fprintf(stderr, "HI/LO native mismatch %08x %08x %08x\n",
                    static_cast<unsigned>(word), static_cast<unsigned>(lhs), static_cast<unsigned>(rhs));
                return false;
            }
#else
            (void)expected;
#endif
            return true;
        };
        for (const auto a : edges)
        {
            for (const auto b : edges)
            {
                if (!compare(a, b))
                {
                    return false;
                }
            }
        }
        for (unsigned i = 0u; i < 256u; ++i)
        {
            const auto a = next_value(seed), b = next_value(seed);
            if (!compare(a, b))
            {
                return false;
            }
        }
        return true;
    });
    std::printf("hilo_scope words=%zu multiply=%zu divide=%zu zero_policy=%zu overflow_policy=%zu total=%zu\n",
        words, multiply, divide, zero, overflow, multiply + divide + zero + overflow);
    return ok && words == 64u && multiply == 24576u && divide + zero + overflow == 8192u && zero != 0u && overflow != 0u;
}
}
