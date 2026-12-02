#pragma once

#include <string>

namespace llvm
{
class Module;
}

namespace llvm_to_c
{
// On failure, output is unchanged. The input must be verified LLVM IR.
bool emit_c(const llvm::Module& module, std::string& output, std::string& error);
}
