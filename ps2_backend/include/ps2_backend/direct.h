#pragma once

#include "ps2_backend/settings.h"

namespace ps2_backend
{
    // Existing Direct transport and defaults, independently of launch execution.
    std::string direct_options_transport(std::string_view tool);
    std::string direct_defaults_transport(const std::filesystem::path& workspace,
                                          const std::filesystem::path& disc,
                                          std::string_view tool);
    void migrate_direct_settings(const t_json& saved, t_options& values,
                                 const std::filesystem::path& workspace);
}
