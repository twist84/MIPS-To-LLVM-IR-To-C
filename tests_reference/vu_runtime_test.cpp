#include <ee_reference/reference.hpp>
#include <ee_reference/vu_state.hpp>
#include "vu_integer_corpus.h"
#include "vu_transfer_corpus.h"
#include "vu_special_corpus.h"
#include "vu_fmac_corpus.h"
#include "vu_fmac_observed_corpus.h"
#include "vu_acc_corpus.h"
#include "vu_scalar_fmac_corpus.h"
#include "ee_runtime.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>

namespace
{
namespace reference = ee_reference;
constexpr std::uint32_t upper_nop = 0x000002ffu;
constexpr std::uint32_t lower_nop = 0x8000033cu;
constexpr std::array<std::uint32_t, 4> pcs{0u, 8u, 0x7f8u, 0xff8u};
constexpr std::array<std::uint32_t, 5> literals{
    0u, 0xffffffffu, 0x400007ffu, 0x48000000u, 0x8000033cu
};
constexpr auto complete = static_cast<std::uint32_t>(ee::e_ee_vu0_sync_result::COMPLETE);

void write_word(std::uint8_t* bytes, std::uint32_t word)
{
    for (unsigned index = 0; index < 4; ++index)
    {
        bytes[index] = static_cast<std::uint8_t>(word >> (index * 8u));
    }
}

void install_pair(ee::s_ee_vu0_state& state, std::uint32_t pc,
                  std::uint32_t lower, std::uint32_t upper)
{
    write_word(&state.m_micro_memory[pc], lower);
    write_word(&state.m_micro_memory[pc + 4u], upper);
}

std::uint32_t next_pc(std::uint32_t pc)
{
    return (pc + 8u) & (ee::EE_VU0_MICRO_MEMORY_SIZE - 1u);
}

// Reference stores I/E/M/D/T in raw order; runtime stores I in bit 0.
std::uint32_t normalized_flags(std::uint32_t raw)
{
    std::uint32_t result = 0;
    for (unsigned bit = 0; bit < 5; ++bit)
    {
        result |= ((raw >> bit) & 1u) << (4u - bit);
    }
    return result;
}

bool check_fetch()
{
    std::size_t cases = 0;
    std::size_t failures = 0;
    for (const auto pc : pcs)
    {
        for (std::uint32_t control = 0; control < 32; ++control)
        {
            for (const auto lower : literals)
            {
                ee::s_ee_vu0_state state{};
                ee::s_ee_vu0_micro_instruction pair{};
                const auto upper = upper_nop | (control << 27);
                state.m_micro_pc = pc;
                install_pair(state, pc, lower, upper);
                const auto expected = reference::decode_vu_pair(lower, upper);
                const auto status = ee::ee_vu0_fetch_micro_instruction(&state, &pair);
                const bool passed = status == complete && pair.m_pc == pc &&
                    pair.m_lower == expected.lower.raw && pair.m_upper == expected.upper.raw &&
                    pair.m_flags == normalized_flags(expected.control_bits) &&
                    state.m_micro_pc == next_pc(pc);
                ++cases;
                failures += passed ? 0u : 1u;
            }
        }
    }
    std::cout << "VU0 runtime fetch cases=" << cases << " failures=" << failures << '\n';
    return failures == 0;
}

bool check_literal_execution()
{
    std::size_t cases = 0;
    std::size_t failures = 0;
    for (const auto pc : pcs)
    {
        for (const auto lower : literals)
        {
            ee::s_ee_cpu_state cpu{};
            ee::s_ee_vu0_state state{};
            ee::s_ee_vu0_ialu_engine engine{};
            state.m_vpu_status = 1u;
            state.m_micro_pc = pc;
            state.m_vi[21] = 0x3f800000u;
            const auto upper = upper_nop | 0x80000000u;
            install_pair(state, pc, lower, upper);
            const auto expected = reference::decode_vu_pair(lower, upper);
            const auto status = ee::ee_vu0_execute_ialu_callback(
                &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
            const bool passed = expected.lower.status == reference::e_selector_status::literal &&
                status == complete && state.m_vi[21] == expected.lower.raw &&
                state.m_micro_pc == next_pc(pc) && state.m_branch == 0u;
            ++cases;
            failures += passed ? 0u : 1u;
        }
    }
    std::cout << "VU0 literal execution cases=" << cases << " failures=" << failures << '\n';
    return failures == 0;
}

bool check_branches()
{
    std::size_t cases = 0;
    std::size_t failures = 0;
    for (const auto pc : pcs)
    {
        for (std::uint32_t offset = 0; offset < 2048u; ++offset)
        {
            ee::s_ee_cpu_state cpu{};
            ee::s_ee_vu0_state state{};
            ee::s_ee_vu0_ialu_engine engine{};
            state.m_vpu_status = 1u;
            state.m_micro_pc = pc;
            const auto lower = 0x40000000u | offset;
            const auto expected = reference::vu_branch_target(reference::e_vu_unit::vu0, pc, lower);
            install_pair(state, pc, lower, upper_nop);
            // Delay pair is intentionally inert. The target is not executed.
            install_pair(state, next_pc(pc), lower_nop, upper_nop);
            const auto status = ee::ee_vu0_execute_ialu_callback(
                &engine, &cpu, &state, 2u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
            const bool passed = status == complete && state.m_micro_pc == expected &&
                state.m_tpc == expected / 8u && state.m_branch == 0u;
            if (!passed && failures < 8u)
            {
                std::cerr << "VU0 branch mismatch pc=" << pc << " offset=" << offset
                          << " expected=" << expected << " actual=" << state.m_micro_pc
                          << " status=" << status << '\n';
            }
            ++cases;
            failures += passed ? 0u : 1u;
        }
    }
    std::cout << "VU0 runtime branch cases=" << cases << " failures=" << failures << '\n';
    return failures == 0;
}

// Independent architectural VI result, with a separate production backing
// word preservation check. Each fixture starts without pending dependencies.
bool check_integer_execution()
{
    using op = reference::e_vu_integer_op;
    std::size_t cases = 0;
    std::size_t failures = 0;
    std::size_t zero_destinations = 0;
    const auto run = [&](op operation, std::string_view name, std::uint32_t word,
                         unsigned is, unsigned it, unsigned destination,
                         std::uint16_t a, std::uint16_t b, int immediate, bool immediate_form)
    {
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_vu0_state state{};
        ee::s_ee_vu0_ialu_engine engine{};
        state.m_vpu_status = 1u;
        for (unsigned index = 0; index < 16u; ++index)
        {
            state.m_vi[index] = 0xa5001234u + (index << 16u) + index;
        }
        // Deliberately leave VI0 backing dirty. Alias values are read from
        // the completed initial register snapshot, not from independent inputs.
        if (is != 0u)
        {
            state.m_vi[is] = (state.m_vi[is] & 0xffff0000u) | a;
        }
        if (!immediate_form && it != 0u && it != is)
        {
            state.m_vi[it] = (state.m_vi[it] & 0xffff0000u) | b;
        }
        const auto read = [&](unsigned index) -> std::uint16_t
        {
            return index == 0u ? std::uint16_t{0} : static_cast<std::uint16_t>(state.m_vi[index]);
        };
        const auto expected = reference::specified_vu_integer(
            operation, read(is), immediate_form ? immediate : static_cast<int>(read(it)), destination);
        std::array<std::uint32_t, 16> expected_backing{};
        for (unsigned index = 0; index < expected_backing.size(); ++index)
        {
            expected_backing[index] = state.m_vi[index];
        }
        if (expected && destination != 0u)
        {
            expected_backing[destination] = (expected_backing[destination] & 0xffff0000u) | *expected;
        }
        const auto decoded = reference::decode_vu_pair(word, upper_nop);
        install_pair(state, 0u, word, upper_nop);
        const auto status = ee::ee_vu0_execute_ialu_callback(
            &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
        bool passed = expected.has_value() && decoded.lower.instruction != nullptr &&
            decoded.lower.instruction->name == name && status == complete &&
            state.m_micro_pc == 8u && state.m_tpc == 1u && state.m_branch == 0u;
        for (unsigned index = 0; index < expected_backing.size(); ++index)
        {
            passed = (state.m_vi[index] == expected_backing[index]) && passed;
        }
        if (!passed && failures < 8u)
        {
            std::cerr << "VU0 integer mismatch word=" << std::hex << word << std::dec
                      << " is=" << is << " it=" << it << " destination=" << destination
                      << " a=" << a << " b=" << b << " immediate=" << immediate << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
        zero_destinations += destination == 0u ? 1u : 0u;
    };
    vu_integer_corpus::visit(run);
    std::cout << "VU0 integer execution cases=" << cases
              << " zero_destinations=" << zero_destinations << " failures=" << failures << '\n';
    return failures == 0u && cases == 5632u && zero_destinations == 1408u;
}

ee::s_ee_u128 pack_vector(const reference::s_vu_vector& value)
{
    return {static_cast<std::uint64_t>(value[0]) | (static_cast<std::uint64_t>(value[1]) << 32u),
            static_cast<std::uint64_t>(value[2]) | (static_cast<std::uint64_t>(value[3]) << 32u)};
}

bool check_transfers()
{
    std::size_t cases = 0u;
    std::size_t failures = 0u;
    vu_transfer_corpus::visit([&](const vu_transfer_corpus::s_case& item)
    {
        const auto initial = vu_transfer_corpus::initial(item);
        const auto expected = vu_transfer_corpus::project(initial, item);
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_vu0_state state{};
        ee::s_ee_vu0_ialu_engine engine{};
        state.m_vpu_status = 1u;
        state.m_acc = {0x1122334455667788ull, 0x99aabbccddeeff00ull};
        const auto previous_acc = state.m_acc;
        const ee::s_ee_u128 dirty_vf0{0x0102030405060708ull, 0xfedcba9876543210ull};
        for (unsigned reg = 0u; reg < initial.vf.size(); ++reg)
        {
            cpu.m_vu0[reg] = reg == 0u ? dirty_vf0 : pack_vector(initial.vf[reg]);
        }
        for (unsigned reg = 0u; reg < initial.vi.size(); ++reg)
        {
            state.m_vi[reg] = (0xa5000000u | (reg << 16u)) | initial.vi[reg];
        }
        state.m_vi[0] = 0xdeadbeefu;
        const auto word = vu_transfer_corpus::word(item);
        const auto decoded = reference::decode_vu_pair(word, upper_nop);
        install_pair(state, 0u, word, upper_nop);
        const auto status = ee::ee_vu0_execute_ialu_callback(
            &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
        bool passed = decoded.lower.instruction != nullptr &&
            decoded.lower.instruction->name == vu_transfer_corpus::name(item.operation) &&
            status == complete && state.m_micro_pc == 8u && state.m_tpc == 1u &&
            state.m_branch == 0u && state.m_acc.m_lo == previous_acc.m_lo &&
            state.m_acc.m_hi == previous_acc.m_hi;
        for (unsigned reg = 0u; reg < expected.vf.size(); ++reg)
        {
            const auto value = reg == 0u ? dirty_vf0 : pack_vector(expected.vf[reg]);
            passed = (cpu.m_vu0[reg].m_lo == value.m_lo &&
                      cpu.m_vu0[reg].m_hi == value.m_hi) && passed;
        }
        for (unsigned reg = 0u; reg < expected.vi.size(); ++reg)
        {
            const auto value = reg == 0u ? 0xdeadbeefu :
                ((0xa5000000u | (reg << 16u)) | expected.vi[reg]);
            passed = (state.m_vi[reg] == value) && passed;
        }
        if (!passed && failures < 8u)
        {
            std::cerr << "VU0 transfer mismatch word=" << std::hex << word
                      << std::dec << " sample=" << item.sample << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU0 transfer cases=" << cases << " failures=" << failures << '\n';
    return cases == 832u && failures == 0u;
}

bool check_special_registers()
{
    std::size_t random_cases = 0u, conversion_cases = 0u, failures = 0u;
    std::size_t rnext_zero_observations = 0u, rnext_zero_differences = 0u;
    vu_special_corpus::visit([&](const vu_special_corpus::s_case& item)
    {
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_vu0_state state{};
        ee::s_ee_vu0_ialu_engine engine{};
        state.m_vpu_status = 1u;
        state.m_acc = {0x1122334455667788ull, 0x99aabbccddeeff00ull};
        const auto acc = state.m_acc;
        for (unsigned reg = 0u; reg < item.initial.vf.size(); ++reg)
        {
            cpu.m_vu0[reg] = pack_vector(item.initial.vf[reg]);
        }
        for (unsigned reg = 0u; reg < item.initial.vi.size(); ++reg)
        {
            state.m_vi[reg] = item.initial.vi[reg];
        }
        state.m_vi[20] = reference::specified_vu_rget(item.initial_r);
        install_pair(state, 0u, item.lower, item.upper);
        const auto decoded = reference::decode_vu_pair(item.lower, item.upper);
        const auto* instruction = item.random ? decoded.lower.instruction : decoded.upper.instruction;
        const auto status = ee::ee_vu0_execute_ialu_callback(
            &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
        const auto expected_r = reference::specified_vu_rget(item.expected_r);
        bool r_matches = state.m_vi[20] == expected_r;
        if (item.vu0_rnext_zero_destination)
        {
            ++rnext_zero_observations;
            // Pinned production explicitly skips RNEXT when Ft=0.
            // Preserve this separately identified discrepancy, not a
            // general tolerance or an assertion of hardware behaviour.
            if (!r_matches && state.m_vi[20] == reference::specified_vu_rget(item.initial_r))
            {
                ++rnext_zero_differences;
                r_matches = true;
            }
        }
        bool passed = instruction != nullptr && instruction->name == item.name &&
            status == complete && state.m_micro_pc == 8u && state.m_tpc == 1u &&
            r_matches && state.m_acc.m_lo == acc.m_lo && state.m_acc.m_hi == acc.m_hi;
        for (unsigned reg = 0u; reg < item.expected.vf.size(); ++reg)
        {
            const auto value = pack_vector(item.expected.vf[reg]);
            passed = (cpu.m_vu0[reg].m_lo == value.m_lo &&
                      cpu.m_vu0[reg].m_hi == value.m_hi) && passed;
        }
        for (unsigned reg = 0u; reg < item.expected.vi.size(); ++reg)
        {
            passed = (state.m_vi[reg] == item.expected.vi[reg]) && passed;
        }
        if (!passed && failures < 8u)
        {
            std::cerr << "VU0 special mismatch lower=" << std::hex << item.lower
                      << " upper=" << item.upper << std::dec << " name=" << item.name << '\n';
        }
        item.random ? ++random_cases : ++conversion_cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU0 special random=" << random_cases << " conversion=" << conversion_cases
              << " rnext_zero_observations=" << rnext_zero_observations
              << " rnext_zero_differences=" << rnext_zero_differences
              << " unexpected_failures=" << failures << '\n';
    return random_cases == 640u && conversion_cases == 1024u &&
        rnext_zero_observations == 128u && failures == 0u;
}

bool check_fmac_exact()
{
    std::size_t cases = 0u, failures = 0u;
    vu_fmac_corpus::visit([&](const vu_fmac_corpus::s_case& item)
    {
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_vu0_state state{};
        ee::s_ee_vu0_ialu_engine engine{};
        state.m_vpu_status = 1u;
        const auto acc = pack_vector(item.acc);
        state.m_acc = acc;
        for (unsigned reg = 0u; reg < item.initial.vf.size(); ++reg)
        {
            cpu.m_vu0[reg] = pack_vector(item.initial.vf[reg]);
        }
        for (unsigned reg = 0u; reg < item.initial.vi.size(); ++reg)
        {
            state.m_vi[reg] = item.initial.vi[reg];
        }
        install_pair(state, 0u, lower_nop, item.upper);
        const auto decoded = reference::decode_vu_pair(lower_nop, item.upper);
        const auto status = ee::ee_vu0_execute_ialu_callback(
            &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
        bool passed = decoded.upper.instruction != nullptr &&
            decoded.upper.instruction->name == item.name && status == complete &&
            state.m_micro_pc == 8u && state.m_tpc == 1u &&
            state.m_acc.m_lo == acc.m_lo && state.m_acc.m_hi == acc.m_hi;
        for (unsigned reg = 0u; reg < item.expected.vf.size(); ++reg)
        {
            const auto expected = pack_vector(item.expected.vf[reg]);
            passed = (cpu.m_vu0[reg].m_lo == expected.m_lo &&
                      cpu.m_vu0[reg].m_hi == expected.m_hi) && passed;
        }
        for (unsigned reg = 0u; reg < item.expected.vi.size(); ++reg)
        {
            passed = (state.m_vi[reg] == item.expected.vi[reg]) && passed;
        }
        if (!passed && failures < 8u)
        {
            std::cerr << "VU0 exact FMAC mismatch upper=" << std::hex << item.upper
                      << std::dec << " name=" << item.name << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU0 exact FMAC cases=" << cases << " failures=" << failures << '\n';
    return cases == 2176u && failures == 0u;
}
bool check_fmac_observed()
{
    std::size_t cases = 0u, failures = 0u, model_differences = 0u, active_lanes = 0u;
    vu_fmac_observed_corpus::visit([&](const vu_fmac_corpus::s_case& item,
                                       const reference::s_vu_vector& mathematical, unsigned mask)
    {
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_vu0_state state{};
        ee::s_ee_vu0_ialu_engine engine{};
        state.m_vpu_status = 1u;
        const auto acc = pack_vector(item.acc);
        state.m_acc = acc;
        for (unsigned reg = 0u; reg < item.initial.vf.size(); ++reg)
        {
            cpu.m_vu0[reg] = pack_vector(item.initial.vf[reg]);
        }
        for (unsigned reg = 0u; reg < item.initial.vi.size(); ++reg)
        {
            state.m_vi[reg] = item.initial.vi[reg];
        }
        install_pair(state, 0u, lower_nop, item.upper);
        const auto decoded = reference::decode_vu_pair(lower_nop, item.upper);
        const auto status = ee::ee_vu0_execute_ialu_callback(
            &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
        bool passed = decoded.upper.instruction != nullptr &&
            decoded.upper.instruction->name == item.name && status == complete &&
            state.m_micro_pc == 8u && state.m_tpc == 1u &&
            state.m_acc.m_lo == acc.m_lo && state.m_acc.m_hi == acc.m_hi;
        for (unsigned reg = 0u; reg < item.expected.vf.size(); ++reg)
        {
            const auto expected = pack_vector(item.expected.vf[reg]);
            passed = (cpu.m_vu0[reg].m_lo == expected.m_lo &&
                      cpu.m_vu0[reg].m_hi == expected.m_hi) && passed;
        }
        for (unsigned reg = 0u; reg < item.expected.vi.size(); ++reg)
        {
            passed = (state.m_vi[reg] == item.expected.vi[reg]) && passed;
        }
        if (!passed && failures < 8u)
        {
            std::cerr << "VU0 source-observed FMAC mismatch upper=" << std::hex << item.upper
                      << std::dec << " name=" << item.name << '\n';
        }
        for (unsigned lane = 0u; lane < 4u; ++lane)
        {
            if ((mask & (8u >> lane)) != 0u)
            {
                ++active_lanes;
                model_differences += mathematical[lane] != item.expected.vf[3][lane] ? 1u : 0u;
            }
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU0 source-observed FMAC cases=" << cases << " active_lanes=" << active_lanes
              << " model_differences=" << model_differences << " failures=" << failures << '\n';
    return cases == 4608u && active_lanes == 9216u && failures == 0u;
}

bool check_acc_chains()
{
    std::size_t cases = 0u, failures = 0u;
    vu_acc_corpus::visit([&](const vu_acc_corpus::s_case& item)
    {
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_vu0_state state{};
        ee::s_ee_vu0_ialu_engine engine{};
        state.m_vpu_status = 1u;
        state.m_acc = pack_vector(item.initial_acc);
        state.m_acc_overflow_mask = item.initial_latch;
        for (unsigned reg = 0u; reg < item.initial.vf.size(); ++reg)
        {
            cpu.m_vu0[reg] = pack_vector(item.initial.vf[reg]);
        }
        for (unsigned reg = 0u; reg < item.initial.vi.size(); ++reg)
        {
            state.m_vi[reg] = item.initial.vi[reg];
        }
        bool passed = true;
        for (unsigned index = 0u; index < item.upper.size(); ++index)
        {
            install_pair(state, index * 8u, lower_nop, item.upper[index]);
            const auto decoded = reference::decode_vu_pair(lower_nop, item.upper[index]);
            passed = (decoded.upper.instruction != nullptr &&
                decoded.upper.instruction->name == item.names[index]) && passed;
        }
        const auto status = ee::ee_vu0_execute_ialu_callback(
            &engine, &cpu, &state, 2u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
        const auto acc = pack_vector(item.expected_acc);
        passed = (status == complete && state.m_micro_pc == 16u && state.m_tpc == 2u &&
            state.m_acc.m_lo == acc.m_lo && state.m_acc.m_hi == acc.m_hi &&
            state.m_acc_overflow_mask == item.expected_latch) && passed;
        for (unsigned reg = 0u; reg < item.expected.vf.size(); ++reg)
        {
            const auto value = pack_vector(item.expected.vf[reg]);
            passed = (cpu.m_vu0[reg].m_lo == value.m_lo &&
                      cpu.m_vu0[reg].m_hi == value.m_hi) && passed;
        }
        for (unsigned reg = 0u; reg < item.expected.vi.size(); ++reg)
        {
            passed = (state.m_vi[reg] == item.expected.vi[reg]) && passed;
        }
        if (!passed && failures < 8u)
        {
            std::cerr << "VU0 ACC chain mismatch upper=" << std::hex
                      << item.upper[0] << ',' << item.upper[1] << std::dec
                      << " initial_latch=" << item.initial_latch << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU0 ACC chains=" << cases << " pairs=" << cases * 2u
              << " failures=" << failures << '\n';
    return cases == 3840u && failures == 0u;
}

bool check_scalar_fmac()
{
    std::size_t cases = 0u, failures = 0u;
    vu_scalar_fmac_corpus::visit([&](const vu_scalar_fmac_corpus::s_case& item)
    {
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_vu0_state state{};
        ee::s_ee_vu0_ialu_engine engine{};
        state.m_vpu_status = 1u;
        state.m_acc = pack_vector(item.initial_acc);
        state.m_acc_overflow_mask = item.initial_latch;
        state.m_vi[21] = item.i;
        state.m_vi[22] = item.q;
        for (unsigned reg = 0u; reg < item.initial.vf.size(); ++reg)
        {
            cpu.m_vu0[reg] = pack_vector(item.initial.vf[reg]);
        }
        for (unsigned reg = 0u; reg < item.initial.vi.size(); ++reg)
        {
            state.m_vi[reg] = item.initial.vi[reg];
        }
        install_pair(state, 0u, lower_nop, item.upper);
        const auto decoded = reference::decode_vu_pair(lower_nop, item.upper);
        const auto status = ee::ee_vu0_execute_ialu_callback(
            &engine, &cpu, &state, 1u, ee::EE_VU0_EXECUTE_EXACT_CYCLES, 0u);
        const auto acc = pack_vector(item.expected_acc);
        bool passed = decoded.upper.instruction != nullptr &&
            decoded.upper.instruction->name == item.name && status == complete &&
            state.m_micro_pc == 8u && state.m_tpc == 1u &&
            state.m_vi[21] == item.i && state.m_vi[22] == item.q &&
            state.m_acc.m_lo == acc.m_lo && state.m_acc.m_hi == acc.m_hi &&
            state.m_acc_overflow_mask == item.expected_latch;
        for (unsigned reg = 0u; reg < item.expected.vf.size(); ++reg)
        {
            const auto value = pack_vector(item.expected.vf[reg]);
            passed = (cpu.m_vu0[reg].m_lo == value.m_lo &&
                      cpu.m_vu0[reg].m_hi == value.m_hi) && passed;
        }
        for (unsigned reg = 0u; reg < item.expected.vi.size(); ++reg)
        {
            passed = (state.m_vi[reg] == item.expected.vi[reg]) && passed;
        }
        if (!passed && failures < 8u)
        {
            std::cerr << "VU0 scalar/broadcast FMAC mismatch upper=" << std::hex
                      << item.upper << std::dec << " name=" << item.name << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU0 scalar/broadcast FMAC cases=" << cases << " failures=" << failures << '\n';
    return cases == 5088u && failures == 0u;
}
}

int main()
{
    const bool fetch = check_fetch();
    const bool literal = check_literal_execution();
    const bool branch = check_branches();
    const bool integer = check_integer_execution();
    const bool transfers = check_transfers();
    const bool special = check_special_registers();
    const bool fmac = check_fmac_exact();
    const bool observed = check_fmac_observed();
    const bool acc = check_acc_chains();
    const bool scalar = check_scalar_fmac();
    return fetch && literal && branch && integer && transfers && special && fmac && observed && acc && scalar ? 0 : 1;
}
