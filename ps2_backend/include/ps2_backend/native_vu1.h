#pragma once

#include "ps2_backend/json.h"

#include <cstdint>
#include <filesystem>

namespace ps2_backend
{
    t_json build_native_vu1_static(const std::filesystem::path& capture,
        const std::filesystem::path& recompiler, const std::filesystem::path& compiler,
        const std::filesystem::path& output, std::uint32_t register_pilots = 0u);
}
