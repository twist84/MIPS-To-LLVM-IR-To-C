#pragma once

#include "ps2_backend/inventory.h"

namespace ps2_backend
{
    // Build captured, linked IRX text with the existing native lifter and
    // LLVM SDK. Publish a complete new modules directory only, retaining
    // original captures and never replacing existing module libraries.
    t_json build_native_iop(const std::filesystem::path& capture,
        const std::filesystem::path& recompiler, const std::filesystem::path& compiler,
        const std::filesystem::path& output, bool stream_output = false);
}
