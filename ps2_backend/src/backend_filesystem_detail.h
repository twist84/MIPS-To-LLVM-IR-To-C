#pragma once

#include <filesystem>

namespace ps2_backend::backend_detail
{
    // Match the existing presence checks, including dangling symlinks.
    // Not the stricter inventory/reparse-point admission policy.
    inline bool path_exists_or_symlink(const std::filesystem::path& path)
    {
        return std::filesystem::exists(path) ||
            std::filesystem::is_symlink(std::filesystem::symlink_status(path));
    }

    // Lexical comparison of already prepared paths, including equality.
    // Does not canonicalize paths or establish filesystem containment.
    inline bool lexical_path_contains(const std::filesystem::path& parent,
        const std::filesystem::path& child)
    {
        const auto relative = child.lexically_relative(parent);
        return !relative.empty() && *relative.begin() != "..";
    }
}
