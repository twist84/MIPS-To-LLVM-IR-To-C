#pragma once

#include "backend_detail.h"
#include "ps2_backend/json.h"

#include <filesystem>
#include <fstream>

namespace ps2_backend::backend_detail
{
    // Write the existing receipt representation. Freshness, locking and
    // atomic publication remain the caller's responsibility.
    inline void write_indented_json(const std::filesystem::path& path,
        const t_json& value, const char* message)
    {
        std::ofstream stream(path, std::ios::binary);
        stream << value.dump(2) << '\n';
        stream.close();
        require(static_cast<bool>(stream), message);
    }
}
