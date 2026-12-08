#pragma once

#include "mips/ir_lifter.h"

namespace mips::detail
{
// Bootstrap IOP AOT context offsets, checked by static_assert in the PS2 IOP runtime.
// Bytes 0–55 contain seven pointers. The emitter's IR templates encode
// several offsets directly, and the runtime callbacks use the CPU pointer.
//  0: GPR array pointer
inline constexpr int k_ctx_hi = 8;
inline constexpr int k_ctx_lo = 16;
// 24: RAM pointer
// 32: CPU pointer
// 40: memory read callback
// 48: memory write callback
inline constexpr int k_ctx_budget = 56;
inline constexpr int k_ctx_executed = 60;
inline constexpr int k_ctx_pc = 64;
inline constexpr int k_ctx_next_pc = 68;
inline constexpr int k_ctx_in_delay = 72;
inline constexpr int k_ctx_branch_pc = 76;

struct s_ir_names
{
    const char* m_label;
    std::string m_prefix;
};

const s_ir_names& ir_names(e_ir_target target);
std::string c32(uint32_t value);

// Append the dispatch body after the caller has emitted region declarations.
void append_region_dispatcher(std::string& router,
    const std::vector<std::vector<uint32_t>>& regions, const std::string& symbol);
}
