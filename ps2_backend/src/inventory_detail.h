#pragma once

#include "backend_detail.h"

#include <filesystem>

namespace ps2_backend::inventory_detail
{
    bool redirected(const std::filesystem::path& path);

    using backend_detail::require;

    bool present(const std::filesystem::path& path);

    void ordinary_directory(const std::filesystem::path& path);

    void ordinary_file(const std::filesystem::path& path);
}
