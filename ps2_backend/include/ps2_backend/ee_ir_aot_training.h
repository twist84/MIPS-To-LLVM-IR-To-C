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
}
