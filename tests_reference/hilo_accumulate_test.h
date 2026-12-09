#pragma once

#include "hilo_accumulate_corpus.h"

namespace
{
bool compare_hilo_accumulate(ee::ee_memory& memory)
{
    using kind = hilo_accumulate_corpus::e_kind;
    std::size_t words = 0u, mac_cases = 0u, transfer_cases = 0u, wraps = 0u;
    std::uint64_t seed = 0x97f63240a2b81cd5ULL;
    constexpr std::array<std::uint64_t, 4> accumulators{
        0u, 0xffffffffffffffffULL, 0x7fffffffffffffffULL, 0x8000000000000000ULL};
    const bool ok = hilo_accumulate_corpus::visit([&](const auto& op, const auto& regs, std::uint32_t word)
    {
        const auto decoded = ee_reference::decode_ee(word);
        if (!decoded.instruction || decoded.status != ee_reference::e_selector_status::recognized ||
            decoded.instruction->name != op.name || ee::decode(entry_pc, word).valid != ee::e_ee_valid::VALID ||
            ee_reference::specified_encoding_fields(*decoded.instruction, word) != ee_reference::e_spec_constraint::matches)
        {
            std::fprintf(stderr, "HI/LO accumulate/transfer decode mismatch %08x\n", static_cast<unsigned>(word));
            return false;
        }
        ++words;
        const auto compare = [&](std::uint64_t a, std::uint64_t b, std::uint64_t accumulator) -> bool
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
            initial.m_hi = next_value(seed);
            initial.m_lo = next_value(seed);
            initial.m_hi1 = next_value(seed);
            initial.m_lo1 = next_value(seed);
            initial.m_sa = 63u;
            initial.m_pc = entry_pc;
            auto& hi = op.bank1 ? initial.m_hi1 : initial.m_hi;
            auto& lo = op.bank1 ? initial.m_lo1 : initial.m_lo;
            if (op.kind == kind::accumulate)
            {
                // Noncanonical high halves must not participate in the 32+32-bit accumulator.
                hi = (hi & 0xffffffff00000000ULL) | (accumulator >> 32u);
                lo = (lo & 0xffffffff00000000ULL) | (accumulator & 0xffffffffULL);
            }
            else if (op.kind == kind::read)
            {
                (op.high ? hi : lo) = a;
            }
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
            auto expected = initial;
            auto& expected_hi = op.bank1 ? expected.m_hi1 : expected.m_hi;
            auto& expected_lo = op.bank1 ? expected.m_lo1 : expected.m_lo;
            if (op.kind == kind::accumulate)
            {
                const auto lhs = static_cast<std::uint32_t>(initial.m_gpr[regs.rs].m_lo);
                const auto rhs = static_cast<std::uint32_t>(initial.m_gpr[regs.rt].m_lo);
                const auto product = op.unsigned_operands ? std::uint64_t{lhs} * rhs :
                    static_cast<std::uint64_t>(signed_word(lhs) * signed_word(rhs));
                const auto sum = accumulator + product;
                wraps += sum < accumulator ? 1u : 0u;
                expected_hi = static_cast<std::uint64_t>(signed_word(static_cast<std::uint32_t>(sum >> 32u)));
                expected_lo = static_cast<std::uint64_t>(signed_word(static_cast<std::uint32_t>(sum)));
                if (regs.rd != 0u)
                {
                    expected.m_gpr[regs.rd].m_lo = expected_lo;
                }
                ++mac_cases;
            }
            else
            {
                if (op.kind == kind::read && regs.rd != 0u)
                {
                    expected.m_gpr[regs.rd].m_lo = op.high ? hi : lo;
                }
                else if (op.kind == kind::write)
                {
                    (op.high ? expected_hi : expected_lo) = initial.m_gpr[regs.rs].m_lo;
                }
                ++transfer_cases;
            }
#ifdef EE_REFERENCE_NATIVE_SCALAR
            cpu = initial;
            const auto function = scalar_native::find(word);
            if (function == nullptr || function(&cpu, nullptr) != 3u || cpu.m_pc != entry_pc + 4u ||
                cpu.m_exit_reason != 3u || !same_hilo_state(cpu, expected))
            {
                std::fprintf(stderr, "HI/LO accumulate/transfer mismatch %08x\n", static_cast<unsigned>(word));
                return false;
            }
#else
            (void)expected;
#endif
            return true;
        };
        for (const auto a : edges)
        {
            if (op.kind == kind::accumulate)
            {
                for (const auto b : edges)
                {
                    for (const auto accumulator : accumulators)
                    {
                        if (!compare(a, b, accumulator))
                        {
                            return false;
                        }
                    }
                }
            }
            else if (!compare(a, 0u, 0u))
            {
                return false;
            }
        }
        for (unsigned i = 0u; i < 256u; ++i)
        {
            const auto a = next_value(seed);
            const auto b = next_value(seed);
            const auto accumulator = next_value(seed);
            if (!compare(a, b, accumulator))
            {
                return false;
            }
        }
        return true;
    });
    std::printf("hilo_accumulate words=%zu mac=%zu transfer=%zu unsigned_carry=%zu\n",
        words, mac_cases, transfer_cases, wraps);
    return ok && words == 64u && mac_cases == 61440u && transfer_cases == 4352u && wraps != 0u;
}
}
