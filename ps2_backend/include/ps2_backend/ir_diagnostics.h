#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <string_view>

namespace ps2_backend
{
    // Scan the emitted EE textual annotation convention, not arbitrary LLVM
    // semantics. Includes the same fallback for older annotation-only IR.
    t_json scan_ee_ir(std::string_view text);
    t_json inspect_ee_ir(const std::filesystem::path& path);
}
