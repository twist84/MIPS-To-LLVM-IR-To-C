#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mips
{
// Selects IR symbol names for the two consumers of the bootstrap ABI.
enum class e_ir_target
{
    iop,
    r3000a
};

struct s_ir_module
{
    std::string m_name;
    uint32_t m_base = 0u;            // guest address of the input bytes
    std::vector<uint8_t> m_text;     // guest instruction bytes
};

// Text of a complete LLVM IR module defining the external function
// `symbol` (i32 (ptr, i32)). Shared helpers are internal to the module.
std::string lift_module_ir(e_ir_target target, const s_ir_module& module,
                               const std::string& symbol);

// Experimental split lowering: each sorted, disjoint list contains ordinary
// resume PCs; delay slots still read the original linked image. Outputs
// one IR module per region plus a module-entry dispatcher. Unowned PCs
// fall back, and transfers between regions return to the CPU scheduler.
// On invalid input neither output is modified. No descriptor ABI change.
bool lift_regions_ir(e_ir_target target, const s_ir_module& module,
    const std::vector<std::vector<uint32_t>>& regions,
    const std::string& symbol, std::vector<std::string>* code,
    std::string* dispatcher);

// Each table entry names a translated module and its entry symbol.
struct s_ir_table_entry
{
    std::string m_name;
    uint32_t m_base = 0u;
    uint32_t m_size = 0u;
    uint64_t m_hash = 0u;
    std::string m_symbol;
};
std::string table_module_ir(e_ir_target target, const std::vector<s_ir_table_entry>& entries,
                                bool windows_exports);
} // namespace mips
