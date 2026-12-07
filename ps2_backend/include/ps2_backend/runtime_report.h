#pragma once

#include "ps2_backend/json.h"

#include <filesystem>

namespace ps2_backend
{
    // Historical report contents bound to the exact bytes read. No runtime
    // authentication or admission claim is implied by a report alone.
    struct s_runtime_report
    {
        t_json data;
        std::string sha256;
    };

    s_runtime_report read_runtime_report(const std::filesystem::path& path);

    // Existing native finalizer's stopped-report projection and checks.
    t_json read_stopped_runtime_report(const std::filesystem::path& path,
        std::uint64_t max_dispatches);

    // Observational report/provenance counters only; no timing/log matching.
    t_json inspect_runtime_observation(const std::filesystem::path& report,
        const std::filesystem::path& provenance);
}
