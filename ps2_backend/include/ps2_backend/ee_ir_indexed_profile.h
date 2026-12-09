#pragma once

#include "ps2_backend/json.h"

#include <string_view>

namespace ps2_backend
{
    // Inspect the exact indexed bytes named by a structurally valid receipt.
    // Missing records and present-but-zero records are distinct. Neither
    // successful parsing nor coverage alone qualifies a training session.
    t_json inspect_ee_ir_indexed_profile(const t_json& receipt, std::string_view bytes);
}
