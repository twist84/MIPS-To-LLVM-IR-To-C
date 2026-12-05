#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <map>

namespace ps2_backend
{
    using t_ir_paths = std::map<std::string, std::filesystem::path>;

    // Read-only experimental batch link planning. No compiler invocation.
    t_json plan_data_link(const std::filesystem::path& metadata,
        const std::filesystem::path& batch, std::string_view receipt_sha256,
        const std::filesystem::path& source, const std::filesystem::path& compiler,
        const std::filesystem::path& output, const t_ir_paths& ir_paths = {});
}
