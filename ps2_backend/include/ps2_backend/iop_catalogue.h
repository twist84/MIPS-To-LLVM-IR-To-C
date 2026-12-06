#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <span>

namespace ps2_backend
{
    t_json inspect_irx_imports(const std::filesystem::path& irx);
    t_json inspect_iop_catalogue(const std::filesystem::path& elf,
                                 const std::filesystem::path& disc);
    // Resolve only explicitly requested names, retaining caller order.
    // Static candidates are not proof of a runtime load or dependency order.
    t_json select_iop_bootstrap(const std::filesystem::path& elf,
                                const std::filesystem::path& disc,
                                std::span<const std::string> names);
}
