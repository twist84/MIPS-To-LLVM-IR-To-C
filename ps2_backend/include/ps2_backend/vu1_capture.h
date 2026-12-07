#pragma once

#include "ps2_backend/json.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ps2_backend
{
    struct s_vu1_capture
    {
        std::string name, sha256;
        std::uint32_t pc{};
        bool operator==(const s_vu1_capture&) const = default;
    };

    // Verify every captured microcode image against the filename identity
    // and retain the exact SHA-256 and entry PC, in filename order.
    std::vector<s_vu1_capture> inspect_vu1_captures(const std::filesystem::path& capture);
    t_json vu1_capture_plan(const std::filesystem::path& capture);
}
