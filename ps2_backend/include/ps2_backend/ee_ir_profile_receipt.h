#pragma once

#include "ps2_backend/json.h"

#include <string>

namespace ps2_backend
{
    // Versioned, structural identity validation only. The collector must
    // independently authenticate every digest and the stopped replay before
    // qualification. Neither operation grants runtime launch authority.
    std::string ee_ir_profile_identity(const t_json& receipt);
    void require_compatible_ee_ir_profiles(const t_json& first, const t_json& second);
}
