#pragma once

#include <string>

namespace mips::detail
{
// Emit the fixed bootstrap runtime IR with the consumer-specific symbol prefix.
std::string helper_ir(const std::string& prefix);
}
