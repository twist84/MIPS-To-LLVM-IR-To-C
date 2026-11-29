#pragma once

// Experimental LLVM IR translation bootstrapped from the PS2 IOP lifter.
// The API and execution assumptions are not yet a PS1 CPU contract. It models
// 32-bit GPRs without load delay slots. Unsupported operations return
// R3000A_AOT_INTERPRET with a resume state for a future runtime interpreter.


#include "mips/ir_lifter.h"

namespace r3000a
{
using s_r3000a_ir_module = mips::s_ir_module;

// Text of a complete LLVM IR module defining the external function
// `symbol` (i32 (ptr, i32)). Shared helpers are internal to the module.
std::string r3000a_lift_module_ir(const s_r3000a_ir_module& module,
                               const std::string& symbol);

// Experimental split lowering: each sorted, disjoint list contains ordinary
// resume PCs; delay slots still read the original linked image. Outputs
// one IR module per region plus a module-entry dispatcher. Unowned PCs
// fall back, and transfers between regions return to the CPU scheduler.
// On invalid input neither output is modified. No descriptor ABI change.
bool r3000a_lift_regions_ir(const s_r3000a_ir_module& module,
    const std::vector<std::vector<uint32_t>>& regions,
    const std::string& symbol, std::vector<std::string>* code,
    std::string* dispatcher);

// Text of the table module: exports r3000a_aot_module_count/r3000a_aot_modules
// for the given (module, symbol, hash) list.
using s_r3000a_ir_table_entry = mips::s_ir_table_entry;
std::string r3000a_table_module_ir(const std::vector<s_r3000a_ir_table_entry>& entries,
                                bool windows_exports);
} // namespace r3000a
