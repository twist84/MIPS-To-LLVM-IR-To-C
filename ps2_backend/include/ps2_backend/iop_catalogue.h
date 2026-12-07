#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <span>

namespace ps2_backend
{
    t_json inspect_irx_imports(const std::filesystem::path& irx);
    t_json inspect_iop_catalogue(const std::filesystem::path& elf,
                                 const std::filesystem::path& disc);
    // Only the final replay's committed SIFRPC diagnostics count as loads.
    // Invalid or incomplete evidence throws without mutating the input.
    t_json reconcile_iop_loadfile(const t_json& catalogue,
                                  const std::filesystem::path& final_log,
                                  std::string_view expected_sha256);
    t_json select_iop_bootstrap(const t_json& catalogue,
                                std::span<const std::string> names);
    // Resolve only explicitly requested names, retaining caller order.
    // Static candidates are not proof of a runtime load or dependency order.
    t_json select_iop_bootstrap(const std::filesystem::path& elf,
                                const std::filesystem::path& disc,
                                std::span<const std::string> names);
}
