#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Canonical runtime P6 RGB8 capture, not a general Netpbm decoder.
    t_json inspect_runtime_ppm(const std::filesystem::path& path);

    // Explicit optional raw and display captures; no archive extraction or
    // rendering equivalence implied by dimensions and file digests.
    t_json inspect_runtime_capture(const std::filesystem::path& report,
        const std::filesystem::path& provenance, const std::filesystem::path& log,
        const std::filesystem::path& raw, const std::filesystem::path& display,
        std::uint64_t first_dispatch = 35000000, std::uint64_t last_dispatch = 39500000);
}
