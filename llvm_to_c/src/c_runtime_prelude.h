#pragma once

#include <iosfwd>

namespace llvm_to_c::detail
{
// Emit the fixed C23 target ABI checks and arithmetic helpers.
void emit_runtime_prelude(std::ostream& out);
}
