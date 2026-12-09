#include <ee_reference/integer_candidate.hpp>
#include "ee_memory.h"
#include "ee_ram_interpreter.h"
#include "scalar_corpus.h"
#ifdef EE_REFERENCE_NATIVE_SCALAR
#include "scalar_native_entries.h"
#endif

#include <array>
#include <cstdint>
#include <cstdio>

namespace
{
using namespace scalar_corpus;

std::uint64_t next_value(std::uint64_t& seed)
{
    seed ^= seed << 13u;
    seed ^= seed >> 7u;
    seed ^= seed << 17u;
    return seed;
}

bool compare_case(ee::ee_memory& memory, std::uint32_t selector,
    const s_registers& regs, std::uint64_t a, std::uint64_t b, std::uint64_t salt,
    bool dirty_zero)
{
    ee::s_ee_cpu_state cpu{};
    ee_reference::s_integer_local_state expected{};
    for (unsigned reg = 0u; reg < 32u; ++reg)
    {
        cpu.m_gpr[reg] = {next_value(salt), next_value(salt)};
    }
    if (!dirty_zero)
    {
        cpu.m_gpr[0] = {};
    }
    if (regs.rs != 0u)
    {
        cpu.m_gpr[regs.rs].m_lo = a;
    }
    if (regs.rt != 0u && regs.rt != regs.rs)
    {
        cpu.m_gpr[regs.rt].m_lo = b;
    }
    for (unsigned reg = 0u; reg < 32u; ++reg)
    {
        expected.gpr[reg] = {cpu.m_gpr[reg].m_lo, cpu.m_gpr[reg].m_hi};
    }
    cpu.m_hi = next_value(salt);
    cpu.m_lo = next_value(salt);
    cpu.m_hi1 = next_value(salt);
    cpu.m_lo1 = next_value(salt);
    cpu.m_sa = static_cast<std::uint32_t>(next_value(salt)) & 127u;
    const auto before = cpu;
    const std::uint32_t word = selector | (regs.rs << 21u) | (regs.rt << 16u) | (regs.rd << 11u);
    if (ee_reference::retire_integer_candidate(expected, word) !=
        ee_reference::e_integer_local_status::completed)
    {
        std::fprintf(stderr, "Reference refused canonical word %08x\n", static_cast<unsigned>(word));
        return false;
    }
#ifdef EE_REFERENCE_NATIVE_SCALAR
    auto native = cpu;
    native.m_pc = entry_pc;
    const auto function = scalar_native::find(word);
    if (function == nullptr || function(&native, nullptr) !=
        static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH) ||
        native.m_pc != entry_pc + 4u || native.m_exit_reason !=
        static_cast<std::uint32_t>(ee::e_ee_exit_reason::EE_EXIT_DISPATCH) ||
        native.m_hi != before.m_hi || native.m_lo != before.m_lo || native.m_hi1 != before.m_hi1 ||
        native.m_lo1 != before.m_lo1 || native.m_sa != before.m_sa)
    {
        std::fprintf(stderr, "Native execution boundary mismatch word %08x\n", static_cast<unsigned>(word));
        return false;
    }
    for (unsigned reg = 0u; reg < 32u; ++reg)
    {
        if (native.m_gpr[reg].m_lo != expected.gpr[reg][0] || native.m_gpr[reg].m_hi != expected.gpr[reg][1])
        {
            std::fprintf(stderr, "Native GPR mismatch word %08x reg %u\n", static_cast<unsigned>(word), reg);
            return false;
        }
    }
#endif
    memory.write32(entry_pc, word);
    const auto result = ee::ee_execute_ram_callback(&cpu, &memory, entry_pc, entry_pc + 4u, 1u);
    if (result.m_result != ee::e_ee_ram_result::RETURNED || result.m_instructions != 1u ||
        result.m_pc != entry_pc + 4u || cpu.m_pc != entry_pc + 4u || result.m_opcode != word ||
        result.m_tlb_writes != 0u || memory.read32(entry_pc) != word ||
        cpu.m_hi != before.m_hi || cpu.m_lo != before.m_lo || cpu.m_hi1 != before.m_hi1 ||
        cpu.m_lo1 != before.m_lo1 || cpu.m_sa != before.m_sa || cpu.m_exit_reason != before.m_exit_reason)
    {
        std::fprintf(stderr, "Execution boundary mismatch word %08x\n", static_cast<unsigned>(word));
        return false;
    }
    for (unsigned reg = 0u; reg < 32u; ++reg)
    {
        if (cpu.m_gpr[reg].m_lo != expected.gpr[reg][0] || cpu.m_gpr[reg].m_hi != expected.gpr[reg][1])
        {
            std::fprintf(stderr, "GPR mismatch word %08x reg %u a %016llx b %016llx dirty_zero %u\n",
                static_cast<unsigned>(word), reg, static_cast<unsigned long long>(a),
                static_cast<unsigned long long>(b), static_cast<unsigned>(dirty_zero));
            return false;
        }
    }
    return true;
}
}

#include "scalar_scope_test.h"
#include "hilo_execution_test.h"
#include "hilo_accumulate_test.h"
#include "packed_execution_test.h"
#include "packed_word_execution_test.h"
#include "packed_half_execution_test.h"
#include "packed_bank_execution_test.h"
#include "packed_div_execution_test.h"
#include "cop0_execution_test.h"
#include "cop0_clock_test.h"
#include "cop0_special_test.h"
#include "cop0_tlb_fields_test.h"
#include "cop0_tlb_probe_test.h"
#include "cop0_tlb_lookup_test.h"
#include "cop0_exception_test.h"
#include "cop0_fault_test.h"
#include "cop0_level2_test.h"
#include "cop0_control_test.h"
#include "cop1_transfer_test.h"
#include "cop1_raw_test.h"
#include "cop1_convert_test.h"
#include "cop1_add_test.h"
#include "cop1_mul_test.h"
#include "cop1_div_test.h"
#include "cop1_sqrt_test.h"
#include "cop1_rsqrt_test.h"
#include "cop1_acc_primitive_test.h"
#include "cop1_mac_test.h"
#include "cop1_acc_mac_test.h"
#include "cop1_acc_chain_test.h"
#include "cop1_flags_chain_test.h"
#include "cop1_branch_test.h"
#include "cop1_historical_root_test.h"
#include "cop1_historical_compare_convert_test.h"
#include "cop1_historical_arithmetic_test.h"
#include "cop1_historical_mul_div_test.h"
#include "cop1_historical_mac_test.h"

int main()
{
    ee::ee_memory memory(0x2000u);
    if (!compare_scalar_scope(memory) || !compare_hilo(memory) || !compare_hilo_accumulate(memory) || !compare_packed(memory) || !compare_packed_word(memory) || !compare_packed_half(memory) || !compare_packed_bank(memory) || !compare_packed_div(memory) || !compare_cop0(memory) || !compare_cop0_clock() || !compare_cop0_special(memory) || !compare_cop0_tlb_fields() || !compare_cop0_tlb_probe() || !compare_cop0_tlb_lookup() || !compare_cop0_exceptions(memory) || !compare_cop0_faults() || !compare_cop0_level2() || !compare_cop0_control(memory) || !compare_cop1_transfers(memory) || !compare_cop1_raw(memory) || !compare_cop1_conversions(memory) || !compare_cop1_add_sub(memory) || !compare_cop1_mul(memory) || !compare_cop1_div(memory) || !compare_cop1_sqrt(memory) || !compare_cop1_rsqrt(memory) || !compare_cop1_acc_primitives(memory) || !compare_cop1_mac(memory) || !compare_cop1_acc_mac(memory) || !compare_cop1_acc_chains() || !compare_cop1_flags_chains() || !compare_cop1_branches() || !compare_cop1_historical_root_overlap() || !compare_cop1_historical_compare_convert(memory) || !compare_cop1_historical_arithmetic(memory) || !compare_cop1_historical_mul_div(memory) || !compare_cop1_historical_mac(memory))
    {
        return 1;
    }
    std::uint64_t seed = 0x8355b7f4b9629a11ULL;
    std::size_t edge_cases = 0u, random_cases = 0u, zero_controls = 0u, reference_controls = 0u;
    for (const auto selector : selectors)
    {
        for (const auto& regs : layouts)
        {
            for (const auto a : edges)
            {
                for (const auto b : edges)
                {
                    if (!compare_case(memory, selector, regs, a, b, next_value(seed), false))
                    {
                        return 1;
                    }
                    ++edge_cases;
                }
            }
            for (unsigned index = 0u; index < 256u; ++index)
            {
                const auto a = next_value(seed);
                const auto b = next_value(seed);
#ifdef EE_REFERENCE_NATIVE_SCALAR
                const auto rotated = regs;
#else
                // Rotate all nonzero register indices, preserving alias topology.
                const auto rotate = [index](unsigned reg) -> unsigned
                {
                    return reg == 0u ? 0u : (reg - 1u + index) % 31u + 1u;
                };
                const s_registers rotated{rotate(regs.rs), rotate(regs.rt), rotate(regs.rd)};
#endif
                if (!compare_case(memory, selector, rotated, a, b, next_value(seed), false))
                {
                    return 1;
                }
                ++random_cases;
            }
            // Deliberately noncanonical backing storage: zero reads must still
            // be zero and discarded writes must not change the backing limbs.
            if (!compare_case(memory, selector, regs, edges[4], edges[11], next_value(seed), true))
            {
                return 1;
            }
            ++zero_controls;
        }
        for (const auto rd : {0u, 3u})
        {
            ee_reference::s_integer_local_state state{};
            state.gpr[3] = {1u, 2u};
            const auto before = state.gpr;
            if (ee_reference::retire_integer_candidate(state, selector | (1u << 21u) |
                (2u << 16u) | (rd << 11u) | (1u << 6u)) != ee_reference::e_integer_local_status::invalid_fields ||
                state.gpr != before)
            {
                return 1;
            }
            ++reference_controls;
        }
    }
    // The pinned candidate does not model these instructions. Do not compare
    // their architectural semantics against an unsupported reference result.
    for (const auto word : {0x00221820u, 0x00221822u, 0x0022182cu, 0x0022182eu,
        0x00021840u, 0x24230001u, 0x00220018u})
    {
        ee_reference::s_integer_local_state state{};
        state.gpr[3] = {1u, 2u};
        const auto before = state.gpr;
        if (ee_reference::retire_integer_candidate(state, word) != ee_reference::e_integer_local_status::unsupported ||
            state.gpr != before)
        {
            return 1;
        }
        ++reference_controls;
    }
#ifdef EE_REFERENCE_NATIVE_SCALAR
    std::puts("scalar_native_fixed_layouts=120");
#endif
    std::printf("scalar_execution edge=%zu random=%zu zero_storage_controls=%zu reference_scope_controls=%zu\n",
        edge_cases, random_cases, zero_controls, reference_controls);
    return edge_cases == 30720u && random_cases == 30720u && zero_controls == 120u && reference_controls == 27u ? 0 : 1;
}
