#pragma once

#include <filesystem>

namespace ps2_backend
{
    // Resolve the unique BOOT2 target of an extracted disc. Throws on
    // malformed configuration, ambiguous names or unsafe filesystem entries.
    // Does not require the target to be an ELF or modify any files.
    std::filesystem::path resolve_boot_elf(const std::filesystem::path& disc_root);
}
