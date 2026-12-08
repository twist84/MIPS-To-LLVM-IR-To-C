#pragma once

#include <filesystem>

namespace ps2_backend::inventory_detail
{
    bool redirected(const std::filesystem::path& path);

    void require(bool condition, const char* message);

    bool present(const std::filesystem::path& path);

    void ordinary_directory(const std::filesystem::path& path);

    void ordinary_file(const std::filesystem::path& path);
}
