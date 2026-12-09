#pragma once

#include "ps2_backend/json.h"

#include <string_view>

namespace ps2_backend
{
    // Offline ORC layout derivation; target strings must come from the
    // independently authenticated bridge session. This does not admit IR
    // for execution or replace the live bridge's guest validation.
    t_json derive_ee_orc_ir_layout(std::string_view ir, std::string_view expected_sha256,
        std::string_view symbol, std::string_view target_triple, std::string_view data_layout);
}
