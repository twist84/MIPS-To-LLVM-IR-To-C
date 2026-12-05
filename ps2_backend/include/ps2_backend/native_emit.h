#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Exact LLVM SDK identity, separate from the historical llvmlite emitter.
    t_json native_target_identity();
    // Compile a verified module into a fresh isolated directory. Never
    // publish objects.json or overwrite an existing native cache.
    t_json emit_native_module(const std::filesystem::path& input,
                              const std::filesystem::path& output, unsigned profile);
}
