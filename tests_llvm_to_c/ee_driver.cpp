#include "ee_runtime.h"
#include "ee_memory.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

extern "C" uint32_t LLVM_TO_C_GUEST(ee::s_ee_cpu_state*, ee::s_ee_runtime*);

namespace
{
struct s_event
{
    uint32_t m_pc, m_opcode, m_kind, m_service;
    uint64_t m_attempt, m_slot;
};

struct s_observer
{
    std::array<s_event, 64> m_events{};
    size_t m_count = 0;
    bool m_reject = false;
};

bool observe(void* user, uint32_t pc, uint32_t opcode, uint32_t kind,
             uint32_t service, uint64_t attempt, uint64_t slot)
{
    auto& observer = *static_cast<s_observer*>(user);
    if (observer.m_count >= observer.m_events.size())
    {
        std::abort();
    }
    observer.m_events[observer.m_count++] = {pc, opcode, kind, service, attempt, slot};
    return !observer.m_reject || observer.m_count != 1u;
}

struct s_vu0_event
{
    uint32_t m_kind, m_mode, m_value, m_pc;
};

struct s_vu0_observer
{
    std::array<s_vu0_event, 16> m_events{};
    size_t m_count = 0;
    bool m_sync_fail = false;
    bool m_control_fail = false;
};

uint32_t vu0_event(void* user, uint32_t kind, uint32_t mode,
                   uint32_t value, uint32_t pc)
{
    auto& observer = *static_cast<s_vu0_observer*>(user);
    if (observer.m_count >= observer.m_events.size())
    {
        std::abort();
    }
    observer.m_events[observer.m_count++] = {kind, mode, value, pc};
    return static_cast<uint32_t>((kind == 0u ? observer.m_sync_fail : observer.m_control_fail) ?
        ee::e_ee_vu0_sync_result::FAILED : ee::e_ee_vu0_sync_result::COMPLETE);
}

uint32_t vu0_sync(void* user, ee::s_ee_cpu_state*, ee::s_ee_vu0_state*,
                  uint32_t mode, uint32_t pc)
{
    return vu0_event(user, 0u, mode, 0u, pc);
}

uint32_t vu0_control(void* user, ee::s_ee_cpu_state*, ee::s_ee_vu0_state*,
                     uint32_t index, uint32_t value, uint32_t pc)
{
    return vu0_event(user, 1u, index, value, pc);
}

void word(uint64_t value)
{
    // Emit each architectural value explicitly: no padding or host pointers.
    std::printf("%016llx ", static_cast<unsigned long long>(value));
}

void snapshot_vu0(const ee::s_ee_vu0_state& vu, ee::ee_memory& memory,
                  const s_vu0_observer& observer)
{
    for (const auto value : vu.m_vi)
    {
        word(value);
    }
    for (const auto reg : {vu.m_acc, vu.m_q, vu.m_p})
    {
        word(reg.m_lo); word(reg.m_hi);
    }
    word(vu.m_mac_flags); word(vu.m_clip_flags); word(vu.m_status_flags);
    word(vu.m_vpu_status); word(vu.m_fbrst); word(vu.m_cmsar1);
    word(vu.m_tpc); word(vu.m_micro_pc); word(vu.m_cycle); word(vu.m_ee_cycle);
    word(vu.m_running); word(vu.m_e_bit); word(vu.m_m_bit);
    for (const auto& entry : vu.m_ialu)
    {
        word(entry.m_register_mask); word(entry.m_latency); word(entry.m_start_cycle);
    }
    word(vu.m_ialu_read_pos); word(vu.m_ialu_write_pos); word(vu.m_ialu_count);
    word(vu.m_branch); word(vu.m_branch_pc); word(vu.m_delay_branch_pc);
    word(vu.m_take_delay_branch); word(vu.m_vi_backup_cycles);
    word(vu.m_vi_backup_register); word(vu.m_vi_backup_old_value);
    word(vu.m_vf_memory_ready_cycle);
    for (const auto& entry : vu.m_vf_memory_issues)
    {
        word(entry.m_ready_cycle); word(entry.m_register); word(entry.m_lane_mask);
    }
    word(vu.m_vf_memory_issue_index); word(vu.m_acc_overflow_mask);
    word(vu.m_q_ready_cycle); word(vu.m_q_pending_bits); word(vu.m_q_pending);
    word(vu.m_q_pending_flags);
    for (const auto& entry : vu.m_clip_issues)
    {
        word(entry.m_ready_cycle); word(entry.m_value);
    }
    for (const auto& entry : vu.m_upper_fmac_issues)
    {
        word(entry.m_ready_cycle); word(entry.m_register);
        word(entry.m_lane_mask); word(entry.m_mac); word(entry.m_product_sticky);
    }
    // Include both full memory fingerprints and every byte of the bounded
    // EE RAM allocation. The fixture does not run VU0 microcode.
    const auto fingerprint = [](const auto& bytes)
    {
        uint64_t hash = 14695981039346656037ull;
        for (const auto byte : bytes)
        {
            hash = (hash ^ byte) * 1099511628211ull;
        }
        return hash;
    };
    word(fingerprint(vu.m_data_memory)); word(fingerprint(vu.m_micro_memory));
    for (uint32_t address = 0u; address < 0x200u; address += 8u)
    {
        word(memory.read64(address));
    }
    word(observer.m_count);
    for (size_t index = 0; index < observer.m_count; ++index)
    {
        const auto& event = observer.m_events[index];
        word(event.m_kind); word(event.m_mode); word(event.m_value); word(event.m_pc);
    }
}

void snapshot(const ee::s_ee_cpu_state& cpu, const ee::s_ee_runtime& rt,
              const s_observer& observer, uint32_t result)
{
    word(result);
    for (const auto& reg : cpu.m_gpr)
    {
        word(reg.m_lo);
        word(reg.m_hi);
    }
    word(cpu.m_hi); word(cpu.m_lo); word(cpu.m_hi1); word(cpu.m_lo1);
    word(cpu.m_sa); word(cpu.m_pc); word(cpu.m_exit_reason); word(cpu.m_pad);
    for (const auto value : cpu.m_cop0)
    {
        word(value);
    }
    for (const auto value : cpu.m_fpr)
    {
        word(value);
    }
    for (const auto& reg : cpu.m_vu0)
    {
        word(reg.m_lo);
        word(reg.m_hi);
    }
    word(cpu.m_fcsr); word(cpu.m_fpu_acc); word(cpu.m_fpu_acc_overflow);
    word(rt.m_guest_instruction_attempts);
    word(rt.m_reference_instruction_slots);
    word(rt.m_timing_observer_failed);
    word(rt.m_last_exception_in_bd_slot);
    word(rt.m_instruction_trace_overflow);
    word(rt.m_instruction_trace_count);
    for (uint32_t index = 0; index < rt.m_instruction_trace_count; ++index)
    {
        const auto& event = rt.m_instruction_trace[index];
        word(event.m_pc); word(event.m_opcode_word); word(event.m_kind);
        word(event.m_hle_service); word(event.m_attempt); word(event.m_reference_slot);
    }
    word(observer.m_count);
    for (size_t index = 0; index < observer.m_count; ++index)
    {
        const auto& event = observer.m_events[index];
        word(event.m_pc); word(event.m_opcode); word(event.m_kind);
        word(event.m_service); word(event.m_attempt); word(event.m_slot);
    }
    std::puts("");
}
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 1;
    }
    const std::string_view mode = argv[1];
    const bool scalar = mode == "scalar";
    const bool control = mode == "control";
    const bool checked_add = mode == "checked-add";
    const bool checked_dadd = mode == "checked-dadd-delay";
    const bool cop1 = mode.starts_with("cop1-");
    const bool mmi = mode == "mmi-o0" || mode == "mmi-o3";
    const bool vu0 = mode.starts_with("vu0-");
    if (!scalar && !control && !checked_add && !checked_dadd && !cop1 && !mmi && !vu0)
    {
        return 2;
    }
    constexpr uint64_t values[] = {
        0u, 1u, 0x7fffffffu, 0x80000000u, 0xffffffffffffffffull,
        0x7fffffffffffffffull, 0x8000000000000000ull, 0x1234567880000001ull
    };
    constexpr uint32_t fp_values[] = {
        0u, 0x80000000u, 0x3f800000u, 0xbf800000u,
        1u, 0x7f800000u, 0x7fc00001u, 0xffffffffu
    };
    constexpr uint64_t packed_values[] = {
        0x0000000000000000ull, 0xffffffffffffffffull,
        0x7fffffff80000000ull, 0x800000007fffffffull,
        0x7fff8000ffff0001ull, 0x807fff0100fe7e81ull,
        0x0123456789abcdefull, 0xfedcba9876543210ull
    };
    static_assert(std::size(packed_values) == std::size(values));
    for (size_t i = 0; i < std::size(values); ++i)
    {
        for (size_t j = 0; j < std::size(values); ++j)
        {
            for (unsigned flags = 0; flags < 4u; ++flags)
            {
                for (unsigned observation = 0; observation < 4u; ++observation)
                {
                    ee::s_ee_cpu_state cpu{};
                    ee::s_ee_runtime runtime{};
                    s_observer observer{};
                    ee::s_ee_vu0_state vu{};
                    s_vu0_observer vu_observer{};
                    ee::ee_memory memory(vu0 ? 0x200u : 0u);
                    std::array<ee::s_ee_instruction_trace_entry, 64> trace{};
                    for (unsigned reg = 1; reg < 32u; ++reg)
                    {
                        cpu.m_gpr[reg] = {0x1234567800000000ull | reg,
                                          0xa500000000000000ull | reg};
                    }
                    cpu.m_gpr[4].m_lo = values[i];
                    cpu.m_gpr[5].m_lo = values[j];
                    cpu.m_gpr[8].m_lo = values[i];
                    cpu.m_gpr[10].m_lo = values[j];
                    cpu.m_gpr[31].m_lo = 0x00300000u;
                    // Vary both halves of both packed inputs independently
                    // across the existing operand and flag combinations.
                    const uint64_t lhs_lo = packed_values[i];
                    const uint64_t lhs_hi = packed_values[(j + flags) % std::size(packed_values)];
                    const uint64_t rhs_lo = packed_values[j];
                    const uint64_t rhs_hi = packed_values[(i + 3u * flags + 1u) % std::size(packed_values)];
                    if (mmi)
                    {
                        cpu.m_gpr[8] = {lhs_lo, lhs_hi};
                        cpu.m_gpr[9] = {rhs_lo, rhs_hi};
                    }
                    cpu.m_hi = 0xdeadbeefdeadbeefull;
                    cpu.m_lo = 0xa5a5a5a5a5a5a5a5ull;
                    cpu.m_hi1 = 0x1122334455667788ull;
                    cpu.m_lo1 = 0x8877665544332211ull;
                    cpu.m_cop0[8] = 0x11223344u;
                    cpu.m_cop0[12] = ((flags & 1u) ? 2u : 0u) | ((flags & 2u) ? 0x400000u : 0u);
                    cpu.m_cop0[13] = 0x4000u | ((flags & 2u) ? 0x80000000u : 0u);
                    cpu.m_cop0[14] = 0xabcdefu;
                    cpu.m_fpr[1] = fp_values[i];
                    cpu.m_fpr[2] = fp_values[j];
                    cpu.m_fcsr = 0xa5923456u;
                    cpu.m_fpu_acc = 0x12345678u;
                    cpu.m_fpu_acc_overflow = 1u;
                    if (cop1)
                    {
                        // Exercise both condition outcomes and accumulator
                        // overflow histories independently of the FP inputs.
                        cpu.m_fcsr = (cpu.m_fcsr & ~0x00800000u) |
                            ((flags & 1u) != 0u ? 0x00800000u : 0u);
                        cpu.m_fpu_acc = fp_values[(i + j + flags) % std::size(fp_values)];
                        cpu.m_fpu_acc_overflow = (flags >> 1u) & 1u;
                        if (mode == "cop1-cvt_s_w")
                        {
                            cpu.m_fpr[1] = static_cast<uint32_t>(values[i]);
                        }
                    }
                    if (vu0)
                    {
                        const auto pack = [](uint32_t lo, uint32_t hi)
                        {
                            return uint64_t{lo} | (uint64_t{hi} << 32u);
                        };
                        cpu.m_gpr[8] = {lhs_lo, lhs_hi};
                        cpu.m_gpr[9].m_lo = (flags & 1u) != 0u ? 0x104u : 0x100u;
                        cpu.m_gpr[31].m_lo = 0x00140000u;
                        cpu.m_vu0[0] = {0u, 0x3f80000000000000ull};
                        for (unsigned reg = 1u; reg < 32u; ++reg)
                        {
                            cpu.m_vu0[reg] = {
                                pack(fp_values[(i + reg - 1u) % 8u], fp_values[(j + reg) % 8u]),
                                pack(fp_values[(i + j + reg) % 8u], fp_values[(i + flags + reg) % 8u])
                            };
                            vu.m_vi[reg] = (0x1234u + reg + static_cast<uint32_t>(i * 17u)) & 0xffffu;
                        }
                        vu.m_acc = {pack(fp_values[i], fp_values[j]),
                                    pack(fp_values[(i + flags) % 8u], fp_values[(j + flags) % 8u])};
                        vu.m_q.m_lo = 0x3f800000u;
                        vu.m_p.m_lo = 0x40000000u;
                        vu.m_mac_flags = 0x1234u;
                        vu.m_status_flags = 0x30u;
                        vu.m_clip_flags = 0x345678u;
                        vu.m_vpu_status = (flags & 1u) != 0u ? 0x100u : 0u;
                        vu.m_acc_overflow_mask = flags;
                        vu.m_cycle = 16u;
                        vu.m_ee_cycle = 16u;
                        vu_observer.m_sync_fail = (flags & 2u) != 0u && (j & 1u) == 0u;
                        vu_observer.m_control_fail = (flags & 2u) != 0u && (j & 1u) != 0u;
                        runtime.m_user = &memory;
                        runtime.m_vu0_state = &vu;
                        runtime.m_vu0_user = &vu_observer;
                        runtime.m_vu0_sync = vu0_sync;
                        runtime.m_vu0_control_user = &vu_observer;
                        runtime.m_vu0_control = vu0_control;
                        if ((flags & 2u) == 0u)
                        {
                            memory.set_ram_range(0u, 0x200u);
                        }
                        for (uint32_t address = 0u; address < 0x200u; address += 8u)
                        {
                            memory.write64(address, 0x0123456789abcdefull ^ (uint64_t{address} << 32u));
                        }
                        memory.write64(0x100u, rhs_lo);
                        memory.write64(0x108u, rhs_hi);
                    }
                    cpu.m_pc = scalar ? 0x00120000u : (control || mmi) ? 0x00100000u :
                               (cop1 || vu0) ? 0x00130000u : 0x00150000u;
                    if (scalar && (flags & 1u))
                    {
                        cpu.m_pc += 22u * 4u;
                        cpu.m_gpr[3].m_lo = 3u;
                        cpu.m_gpr[4].m_lo = 5u;
                    }
                    if (observation != 0u)
                    {
                        runtime.m_timing_observer = observe;
                        runtime.m_timing_observer_user = &observer;
                        observer.m_reject = observation == 3u;
                    }
                    if (observation >= 2u)
                    {
                        runtime.m_instruction_trace = trace.data();
                        runtime.m_instruction_trace_capacity = static_cast<uint32_t>(trace.size());
                    }
                    const uint32_t result = LLVM_TO_C_GUEST(&cpu, &runtime);
                    if (cpu.m_gpr[0].m_lo != 0u || cpu.m_gpr[0].m_hi != 0u ||
                        result != cpu.m_exit_reason ||
                        runtime.m_instruction_trace_count > trace.size() ||
                        runtime.m_instruction_trace_overflow != 0u ||
                        (observation == 3u && observer.m_count != 0u &&
                         (observer.m_count != 1u || runtime.m_timing_observer_failed != 1u)))
                    {
                        return 3;
                    }
                    // A few independent known outcomes prevent a matched
                    // but accidentally unexecuted fixture from passing.
                    if (scalar && (result != 3u || cpu.m_pc != 0x0012007cu ||
                        runtime.m_guest_instruction_attempts != ((flags & 1u) ? 9u : 31u)))
                    {
                        return 4;
                    }
                    if (mode == "cop1-c_eq" && (result != 3u || cpu.m_pc != 0x00130004u))
                    {
                        return 5;
                    }
                    if ((checked_add || checked_dadd) && i == 1u && j == 1u &&
                        (result != 0u || cpu.m_pc != 0x00300000u || cpu.m_gpr[6].m_lo != 2u))
                    {
                        return 6;
                    }
                    if ((checked_add && i == 2u && j == 1u) ||
                        (checked_dadd && i == 5u && j == 1u))
                    {
                        if (result != 1u || ((cpu.m_cop0[13] >> 2u) & 31u) != 12u ||
                            runtime.m_last_exception_in_bd_slot != checked_dadd)
                        {
                            return 7;
                        }
                    }
                    if (cop1 && runtime.m_guest_instruction_attempts == 0u)
                    {
                        return 8;
                    }
                    if (mmi && observation != 3u)
                    {
                        // Independently anchor the fixture's execution and
                        // source/destination aliasing. Do not reproduce the
                        // MMI emitter in the C backend.
                        const auto matches = [&](unsigned reg, uint64_t lo, uint64_t hi)
                        {
                            return cpu.m_gpr[reg].m_lo == lo && cpu.m_gpr[reg].m_hi == hi;
                        };
                        if (runtime.m_guest_instruction_attempts == 0u ||
                            cpu.m_gpr[4].m_lo != 0x1234u ||
                            cpu.m_gpr[14].m_lo != 0x5678u ||
                            !matches(7u, lhs_lo & rhs_lo, lhs_hi & rhs_hi) ||
                            !matches(10u, lhs_lo ^ rhs_lo, lhs_hi ^ rhs_hi) ||
                            !matches(11u, lhs_lo | rhs_lo, lhs_hi | rhs_hi) ||
                            !matches(12u, ~(lhs_lo | rhs_lo), ~(lhs_hi | rhs_hi)) ||
                            !matches(8u, lhs_lo & rhs_lo, lhs_hi & rhs_hi) ||
                            !matches(13u, (lhs_lo & rhs_lo) ^ rhs_lo, (lhs_hi & rhs_hi) ^ rhs_hi))
                        {
                            return 9;
                        }
                    }
                    if (vu0)
                    {
                        if (runtime.m_guest_instruction_attempts == 0u)
                        {
                            return 10;
                        }
                        // Independent success-path check: the aligned LQC2
                        // to VF6 consumes both halves of the real RAM value.
                        if (mode == "vu0-lqc2_vf6" && (flags & 1u) == 0u &&
                            observation != 3u &&
                            (result != 3u || cpu.m_vu0[6].m_lo != rhs_lo ||
                             cpu.m_vu0[6].m_hi != rhs_hi))
                        {
                            return 11;
                        }
                        snapshot_vu0(vu, memory, vu_observer);
                    }
                    snapshot(cpu, runtime, observer, result);
                }
            }
        }
    }
    return 0;
}
