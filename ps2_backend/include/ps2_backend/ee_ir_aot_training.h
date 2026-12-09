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
}
