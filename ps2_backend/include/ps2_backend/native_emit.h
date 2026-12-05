#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <optional>

namespace ps2_backend
{
    // Exact LLVM SDK identity, separate from the historical llvmlite emitter.
    t_json native_target_identity();
    // Compile a verified module into a fresh isolated directory. Never
    // publish objects.json or overwrite an existing native cache.
    struct s_previous_batch
    {
        std::filesystem::path directory;
        std::string receipt_sha256;
    };

    // The manifest lists the entire desired module inventory. Reuse is
    // confined to an independently identified, immutable previous receipt.
    t_json emit_native_batch(const std::filesystem::path& manifest,
        const std::filesystem::path& output, const std::filesystem::path& emitter,
        unsigned profile, unsigned workers, const std::optional<s_previous_batch>& previous = {});

    t_json emit_native_module(const std::filesystem::path& input,
                              const std::filesystem::path& output, unsigned profile);
}
