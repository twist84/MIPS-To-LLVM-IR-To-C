#include "r3000a/ir_lifter.h"

namespace r3000a
{
std::string r3000a_lift_module_ir(const s_r3000a_ir_module& module,
    const std::string& symbol)
{
    return mips::lift_module_ir(mips::e_ir_target::r3000a, module, symbol);
}

bool r3000a_lift_regions_ir(const s_r3000a_ir_module& module,
    const std::vector<std::vector<uint32_t>>& regions,
    const std::string& symbol, std::vector<std::string>* code,
    std::string* dispatcher)
{
    return mips::lift_regions_ir(mips::e_ir_target::r3000a, module, regions, symbol,
        code, dispatcher);
}

std::string r3000a_table_module_ir(const std::vector<s_r3000a_ir_table_entry>& entries,
    bool windows_exports)
{
    return mips::table_module_ir(mips::e_ir_target::r3000a, entries, windows_exports);
}
} // namespace r3000a
