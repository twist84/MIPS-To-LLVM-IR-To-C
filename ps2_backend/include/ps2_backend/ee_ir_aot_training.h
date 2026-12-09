#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <string_view>

namespace ps2_backend
{
    // Isolated experimental Clang IR instrumentation and object emission.
    // The exact canonical and lowered bytes are retained in a fresh directory.
    // No cache publication, link admission or profile qualification.
    t_json emit_ee_aot_training_object(const std::filesystem::path& input,
        std::string_view input_sha256, std::string_view symbol,
        const std::filesystem::path& compiler, std::string_view compiler_sha256,
        const std::filesystem::path& destination);
    // Check the actual relocatable object's instrumentation sections and
    // exported guest entry. Not a full machine-code equivalence proof.
    t_json inspect_ee_aot_training_object(const std::filesystem::path& object,
        std::string_view expected_sha256, const t_json& layout, std::string_view triple);

    // Emit every AOT input in a hash-bound retained inventory. The resulting
    // complete batch is isolated; ORC modules are never compiled as AOT.
    t_json emit_ee_aot_training_batch(const std::filesystem::path& inventory,
        std::string_view inventory_sha256, const std::filesystem::path& compiler,
        std::string_view compiler_sha256, const std::filesystem::path& destination);
    // Read-only training link plan. Retain the normal dispatch/runtime
    // support commands, replacing only the guest object response inventory.
    // The compiler-rt archive is a caller-identified, hashed input; this
    // function does not execute the link or qualify the resulting library.
    t_json plan_ee_aot_training_link(const std::filesystem::path& metadata,
        const std::filesystem::path& reference_generation, std::string_view generation_sha256,
        const std::filesystem::path& training_batch, std::string_view batch_sha256,
        const std::filesystem::path& source, const std::filesystem::path& driver,
        const std::filesystem::path& profile_runtime, std::string_view profile_runtime_sha256,
        const std::filesystem::path& output);
    // Execute an isolated training link from the authenticated planner.
    // Reserve a fresh directory, retain command/output receipts, and never
    // publish an active generation or authorize a guest launch.
    t_json execute_ee_aot_training_link(const std::filesystem::path& metadata,
        const std::filesystem::path& reference_generation, std::string_view generation_sha256,
        const std::filesystem::path& training_batch, std::string_view batch_sha256,
        const std::filesystem::path& source, const std::filesystem::path& driver,
        const std::filesystem::path& profile_runtime, std::string_view profile_runtime_sha256,
        const std::filesystem::path& destination);
}
