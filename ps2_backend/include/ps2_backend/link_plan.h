#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <map>

namespace ps2_backend
{
    class c_incremental_inventory;

    using t_ir_paths = std::map<std::string, std::filesystem::path>;

    // Read-only experimental batch link planning. No compiler invocation.
    t_json plan_data_link(const std::filesystem::path& metadata,
        const std::filesystem::path& batch, std::string_view receipt_sha256,
        const std::filesystem::path& source, const std::filesystem::path& compiler,
        const std::filesystem::path& output, const t_ir_paths& ir_paths = {});

    // Only for an enclosing generation authentication transaction holding
    // the shared IR and active-pointer locks. The caller must supply a
    // freshly verified shared-source receipt and repeat full source
    // verification before returning or publishing. No CLI/linking path
    // accepts caller-supplied hashes as authority.
    t_json plan_data_link_verified_source(const std::filesystem::path& metadata,
        const std::filesystem::path& batch, std::string_view receipt_sha256,
        const std::filesystem::path& source, const std::filesystem::path& compiler,
        const std::filesystem::path& output, const t_json& verified_source,
        c_incremental_inventory* inventory = nullptr);
}
