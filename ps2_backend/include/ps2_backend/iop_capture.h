#pragma once

#include "ps2_backend/inventory.h"

namespace ps2_backend
{
    // Read-only preparation inventory. Verify the runtime's FNV-1a hash
    // and bind SHA-256 identities before assigning portable module names.
    // This does not compile or authorize an IOP library.
    t_json inspect_iop_captures(const std::filesystem::path& capture);
}
