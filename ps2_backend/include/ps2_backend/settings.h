#pragma once

#include "ps2_backend/json.h"
#include "ps2_backend/options.h"

#include <filesystem>

namespace ps2_backend
{
    // Migrate explicitly saved options, not a new set of defaults. The
    // launcher continues to restore absent values from its existing defaults.
    t_options migrate_legacy_runtime_settings(const t_json& saved);

    // Read-only conversion of legacy Python launcher preferences, including
    // Direct argv. The original file is untouched.
    t_options migrate_legacy_settings(const t_json& saved,
                                      const std::filesystem::path& workspace);
    std::string settings_transport(const t_options& values);
}
