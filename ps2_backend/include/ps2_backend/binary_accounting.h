#pragma once

#include "ps2_backend/json.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace ps2_backend
{
    // Read-only byte accounting, not an executable loader or admission check.
    t_json binary_accounting(std::span<const std::uint8_t> data, std::string_view mode);
    t_json inspect_binary_accounting(const std::filesystem::path& path, std::string_view mode);
}
