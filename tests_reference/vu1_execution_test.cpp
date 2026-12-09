#include <ee_reference/reference.hpp>
#include <ee_reference/vu_state.hpp>
#include "vu_integer_corpus.h"
#include "vu_transfer_corpus.h"
#include "vu_special_corpus.h"
#include "vu_fmac_corpus.h"
#include "vu_fmac_observed_corpus.h"
#include "vu_acc_corpus.h"
#include "vu_scalar_fmac_corpus.h"
#include "ee_vu1.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

namespace
{
namespace reference = ee_reference;
using op = reference::e_vu_integer_op;
using t_memory = std::array<std::uint8_t, ee::c_ee_vu1::k_memory_size>;
constexpr std::uint32_t upper_nop = 0x000002ffu;
constexpr std::uint32_t lower_nop = 0x8000033cu;

void install_pair(t_memory& code, unsigned pc, std::uint32_t lower, std::uint32_t upper)
{
    for (unsigned index = 0u; index < 4u; ++index)
    {
        code[pc + index] = static_cast<std::uint8_t>(lower >> (index * 8u));
        code[pc + 4u + index] = static_cast<std::uint8_t>(upper >> (index * 8u));
    }
}

ee::s_ee_vu1_state initial_state()
{
    ee::s_ee_vu1_state state{};
    state.m_initialized = true;
    state.m_vf[0] = reference::specified_vf0;
    for (unsigned reg = 1u; reg < state.m_vf.size(); ++reg)
    {
        for (unsigned lane = 0u; lane < 4u; ++lane)
        {
            state.m_vf[reg][lane] = 0x12345678u ^ (reg << 24u) ^ (lane << 16u);
        }
    }
    for (unsigned reg = 1u; reg < state.m_vi.size(); ++reg)
    {
        state.m_vi[reg] = static_cast<std::uint16_t>(0x1234u + reg);
    }
    state.m_acc = {1u, 2u, 3u, 4u};
    return state;
}

// Explicit interpreter slices avoid silently exercising an AOT entry.
bool execute(ee::s_ee_vu1_state& state, std::uint32_t word, std::uint32_t upper = upper_nop)
{
    t_memory code{};
    t_memory data{};
    data.fill(0xa5u);
    const auto previous_data = data;
    install_pair(code, 0u, word, upper | 0x40000000u);
    install_pair(code, 8u, lower_nop, upper_nop);
    std::vector<std::uint8_t> path1;
    ee::s_ee_vu1_issue issue{};
    auto execution = ee::c_ee_vu1::begin_execution(state, 0u);
    if (!execution)
    {
        return false;
    }
    const auto status = ee::c_ee_vu1::run_slice(
        *execution, state, code, data, 0u, 0u, 2u, path1, &issue);
    return status == ee::e_ee_vu1_slice::completed && issue.m_steps == 2u &&
        issue.m_pc == 8u && state.m_tpc == 16u &&
        path1.empty() && data == previous_data;
}

bool check_integer_execution()
{
    std::size_t cases = 0u;
    std::size_t failures = 0u;
    std::size_t zero_destinations = 0u;
    vu_integer_corpus::visit([&](op operation, std::string_view name, std::uint32_t word,
                                  unsigned is, unsigned it, unsigned destination,
                                  std::uint16_t a, std::uint16_t b, int immediate, bool immediate_form)
    {
        auto state = initial_state();
        if (is != 0u)
        {
            state.m_vi[is] = a;
        }
        if (!immediate_form && it != 0u && it != is)
        {
            state.m_vi[it] = b;
        }
        const auto expected = reference::specified_vu_integer(
            operation, state.m_vi[is],
            immediate_form ? immediate : static_cast<int>(state.m_vi[it]), destination);
        auto expected_vi = state.m_vi;
        const auto previous_vf = state.m_vf;
        const auto previous_acc = state.m_acc;
        if (expected && destination != 0u)
        {
            expected_vi[destination] = *expected;
        }
        const auto decoded = reference::decode_vu_pair(word, upper_nop);
        const bool completed = execute(state, word);
        const bool passed = expected.has_value() && decoded.lower.instruction != nullptr &&
            decoded.lower.instruction->name == name && completed &&
            state.m_vi == expected_vi && state.m_vf == previous_vf && state.m_acc == previous_acc;
        if (!passed && failures < 8u)
        {
            std::cerr << "VU1 integer mismatch word=" << std::hex << word << std::dec
                      << " is=" << is << " it=" << it << " destination=" << destination
                      << " a=" << a << " b=" << b << " immediate=" << immediate << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
        zero_destinations += destination == 0u ? 1u : 0u;
    });
    std::cout << "VU1 integer execution cases=" << cases
              << " zero_destinations=" << zero_destinations << " failures=" << failures << '\n';
    return failures == 0u && cases == 5632u && zero_destinations == 1408u;
}

bool check_vector_transfers()
{
    struct s_layout
    {
        unsigned source, destination;
    };
    constexpr std::array<s_layout, 6> layouts{{
        {1u, 2u}, {1u, 1u}, {0u, 2u}, {1u, 0u}, {0u, 0u}, {31u, 30u}
    }};
    std::size_t cases = 0u;
    std::size_t failures = 0u;
    for (const auto& regs : layouts)
    {
        for (unsigned mask = 0u; mask < 16u; ++mask)
        {
            for (unsigned rotate = 0u; rotate < 2u; ++rotate)
            {
                auto state = initial_state();
                auto expected_vf = state.m_vf;
                const auto previous_vi = state.m_vi;
                const auto previous_acc = state.m_acc;
                const auto source = state.m_vf[regs.source];
                // MR32 rotation uses the pinned reference's x/y/z/w mapping.
                const auto vector = rotate != 0u ?
                    reference::s_vu_vector{source[1], source[2], source[3], source[0]} : source;
                expected_vf[regs.destination] = reference::specified_vu_vector_write(
                    expected_vf[regs.destination], vector, mask, regs.destination);
                const auto word = 0x8000033cu | (mask << 21u) |
                    (regs.destination << 16u) | (regs.source << 11u) | rotate;
                const auto decoded = reference::decode_vu_pair(word, upper_nop);
                const bool completed = execute(state, word);
                const bool passed = decoded.lower.instruction != nullptr &&
                    decoded.lower.instruction->name == (rotate != 0u ? "mr32" : "move") &&
                    completed && state.m_vf == expected_vf &&
                    state.m_vi == previous_vi && state.m_acc == previous_acc;
                if (!passed && failures < 8u)
                {
                    std::cerr << "VU1 vector transfer mismatch word=" << std::hex << word
                              << std::dec << " mask=" << mask << '\n';
                }
                ++cases;
                failures += passed ? 0u : 1u;
            }
        }
    }
    std::cout << "VU1 vector transfer cases=" << cases << " failures=" << failures << '\n';
    return cases == 192u && failures == 0u;
}

bool check_integer_vector_transfers()
{
    std::size_t cases = 0u;
    std::size_t failures = 0u;
    vu_transfer_corpus::visit([&](const vu_transfer_corpus::s_case& item)
    {
        using transfer = vu_transfer_corpus::e_transfer;
        if (item.operation == transfer::move || item.operation == transfer::mr32)
        {
            return; // Existing ER5.2b coverage remains unchanged.
        }
        const auto initial = vu_transfer_corpus::initial(item);
        const auto expected = vu_transfer_corpus::project(initial, item);
        auto state = initial_state();
        state.m_vf = initial.vf;
        state.m_vi = initial.vi;
        const auto previous_acc = state.m_acc;
        const auto word = vu_transfer_corpus::word(item);
        const auto decoded = reference::decode_vu_pair(word, upper_nop);
        const bool completed = execute(state, word);
        const bool passed = decoded.lower.instruction != nullptr &&
            decoded.lower.instruction->name == vu_transfer_corpus::name(item.operation) &&
            completed && state.m_vf == expected.vf && state.m_vi == expected.vi &&
            state.m_acc == previous_acc;
        if (!passed && failures < 8u)
        {
            std::cerr << "VU1 integer/vector transfer mismatch word=" << std::hex << word
                      << std::dec << " sample=" << item.sample << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU1 integer/vector transfer cases=" << cases << " failures=" << failures << '\n';
    return cases == 640u && failures == 0u;
}

bool check_special_registers()
{
    std::size_t random_cases = 0u, conversion_cases = 0u, failures = 0u;
    vu_special_corpus::visit([&](const vu_special_corpus::s_case& item)
    {
        auto state = initial_state();
        state.m_vf = item.initial.vf;
        state.m_vi = item.initial.vi;
        state.m_r = item.initial_r;
        const auto acc = state.m_acc;
        const auto decoded = reference::decode_vu_pair(item.lower, item.upper);
        const auto* instruction = item.random ? decoded.lower.instruction : decoded.upper.instruction;
        const bool completed = execute(state, item.lower, item.upper);
        const bool passed = instruction != nullptr && instruction->name == item.name &&
            completed && state.m_vf == item.expected.vf && state.m_vi == item.expected.vi &&
            state.m_acc == acc && state.m_r == item.expected_r;
        if (!passed && failures < 8u)
        {
            std::cerr << "VU1 special mismatch lower=" << std::hex << item.lower
                      << " upper=" << item.upper << std::dec << " name=" << item.name << '\n';
        }
        item.random ? ++random_cases : ++conversion_cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU1 special random=" << random_cases << " conversion=" << conversion_cases
              << " failures=" << failures << '\n';
    return random_cases == 640u && conversion_cases == 1024u && failures == 0u;
}

bool check_fmac_exact()
{
    std::size_t cases = 0u, failures = 0u;
    vu_fmac_corpus::visit([&](const vu_fmac_corpus::s_case& item)
    {
        auto state = initial_state();
        state.m_vf = item.initial.vf;
        state.m_vi = item.initial.vi;
        state.m_acc = item.acc;
        const auto decoded = reference::decode_vu_pair(lower_nop, item.upper);
        const bool completed = execute(state, lower_nop, item.upper);
        const bool passed = decoded.upper.instruction != nullptr &&
            decoded.upper.instruction->name == item.name && completed &&
            state.m_vf == item.expected.vf && state.m_vi == item.expected.vi &&
            state.m_acc == item.acc;
        if (!passed && failures < 8u)
        {
            std::cerr << "VU1 exact FMAC mismatch upper=" << std::hex << item.upper
                      << std::dec << " name=" << item.name << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU1 exact FMAC cases=" << cases << " failures=" << failures << '\n';
    return cases == 2176u && failures == 0u;
}
bool check_fmac_observed()
{
    std::size_t cases = 0u, failures = 0u, model_differences = 0u, active_lanes = 0u;
    vu_fmac_observed_corpus::visit([&](const vu_fmac_corpus::s_case& item,
                                       const reference::s_vu_vector& mathematical, unsigned mask)
    {
        auto state = initial_state();
        state.m_vf = item.initial.vf;
        state.m_vi = item.initial.vi;
        state.m_acc = item.acc;
        const auto decoded = reference::decode_vu_pair(lower_nop, item.upper);
        const bool completed = execute(state, lower_nop, item.upper);
        const bool passed = decoded.upper.instruction != nullptr &&
            decoded.upper.instruction->name == item.name && completed &&
            state.m_vf == item.expected.vf && state.m_vi == item.expected.vi &&
            state.m_acc == item.acc;
        if (!passed && failures < 8u)
        {
            std::cerr << "VU1 source-observed FMAC mismatch upper=" << std::hex << item.upper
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
    std::cout << "VU1 source-observed FMAC cases=" << cases << " active_lanes=" << active_lanes
              << " model_differences=" << model_differences << " failures=" << failures << '\n';
    return cases == 4608u && active_lanes == 9216u && failures == 0u;
}

bool check_acc_chains()
{
    std::size_t cases = 0u, failures = 0u;
    vu_acc_corpus::visit([&](const vu_acc_corpus::s_case& item)
    {
        auto state = initial_state();
        state.m_vf = item.initial.vf;
        state.m_vi = item.initial.vi;
        state.m_acc = item.initial_acc;
        state.m_acc_overflow_mask = item.initial_latch;
        t_memory code{};
        t_memory data{};
        data.fill(0xa5u);
        const auto previous_data = data;
        bool passed = true;
        for (unsigned index = 0u; index < item.upper.size(); ++index)
        {
            const auto decoded = reference::decode_vu_pair(lower_nop, item.upper[index]);
            passed = (decoded.upper.instruction != nullptr &&
                decoded.upper.instruction->name == item.names[index]) && passed;
            install_pair(code, index * 8u, lower_nop, item.upper[index] |
                (index == 0u ? 0x40000000u : 0u));
        }
        std::vector<std::uint8_t> path1;
        ee::s_ee_vu1_issue issue{};
        auto execution = ee::c_ee_vu1::begin_execution(state, 0u);
        const auto status = execution ? ee::c_ee_vu1::run_slice(
            *execution, state, code, data, 0u, 0u, 2u, path1, &issue) :
            ee::e_ee_vu1_slice::rejected;
        passed = (status == ee::e_ee_vu1_slice::completed && issue.m_steps == 2u &&
            issue.m_pc == 8u && state.m_tpc == 16u && path1.empty() &&
            data == previous_data && state.m_vf == item.expected.vf &&
            state.m_vi == item.expected.vi && state.m_acc == item.expected_acc &&
            state.m_acc_overflow_mask == item.expected_latch) && passed;
        if (!passed && failures < 8u)
        {
            std::cerr << "VU1 ACC chain mismatch upper=" << std::hex
                      << item.upper[0] << ',' << item.upper[1] << std::dec
                      << " initial_latch=" << item.initial_latch << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU1 ACC chains=" << cases << " pairs=" << cases * 2u
              << " failures=" << failures << '\n';
    return cases == 3840u && failures == 0u;
}

bool check_scalar_fmac()
{
    std::size_t cases = 0u, failures = 0u;
    vu_scalar_fmac_corpus::visit([&](const vu_scalar_fmac_corpus::s_case& item)
    {
        auto state = initial_state();
        state.m_vf = item.initial.vf;
        state.m_vi = item.initial.vi;
        state.m_acc = item.initial_acc;
        state.m_acc_overflow_mask = item.initial_latch;
        state.m_i = item.i;
        state.m_q = item.q;
        const auto decoded = reference::decode_vu_pair(lower_nop, item.upper);
        const bool completed = execute(state, lower_nop, item.upper);
        const bool passed = decoded.upper.instruction != nullptr &&
            decoded.upper.instruction->name == item.name && completed &&
            state.m_vf == item.expected.vf && state.m_vi == item.expected.vi &&
            state.m_acc == item.expected_acc && state.m_acc_overflow_mask == item.expected_latch &&
            state.m_i == item.i && state.m_q == item.q;
        if (!passed && failures < 8u)
        {
            std::cerr << "VU1 scalar/broadcast FMAC mismatch upper=" << std::hex
                      << item.upper << std::dec << " name=" << item.name << '\n';
        }
        ++cases;
        failures += passed ? 0u : 1u;
    });
    std::cout << "VU1 scalar/broadcast FMAC cases=" << cases << " failures=" << failures << '\n';
    return cases == 5088u && failures == 0u;
}
}

int main()
{
    const bool integer = check_integer_execution();
    const bool transfers = check_vector_transfers();
    const bool integer_vector = check_integer_vector_transfers();
    const bool special = check_special_registers();
    const bool fmac = check_fmac_exact();
    const bool observed = check_fmac_observed();
    const bool acc = check_acc_chains();
    const bool scalar = check_scalar_fmac();
    return integer && transfers && integer_vector && special && fmac && observed && acc && scalar ? 0 : 1;
}
