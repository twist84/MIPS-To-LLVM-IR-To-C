#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ps2_backend
{
    // Resolve the unique BOOT2 target of an extracted disc. Throws on
    // malformed configuration, ambiguous names or unsafe filesystem entries.
    // Does not require the target to be an ELF or modify any files.
    std::filesystem::path resolve_boot_elf(const std::filesystem::path& disc_root);
    std::optional<std::vector<std::string>> parse_disc_irx(std::string_view guest);
    std::optional<std::filesystem::path> resolve_disc_irx(
        const std::filesystem::path& disc_root, std::string_view guest);
}
