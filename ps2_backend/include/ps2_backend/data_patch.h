#pragma once

#include "ps2_backend/json.h"
#include <filesystem>
#include "ps2_backend/pnach.h"
#include <span>
#include <vector>

namespace ps2_backend
{
    struct s_data_patch_selection
    {
        std::filesystem::path directory;
        std::string sha256;
        std::vector<std::string> groups;
        // True only for a certified restart-only mixed Hybrid JIT selection.
        bool partition_mixed{};
        bool operator==(const s_data_patch_selection&) const = default;
    };

    struct s_catalogue;

    // Select only the RAM arm of an authenticated mixed selection. The
    // caller must authenticate the complete executable/RAM union as well.
    std::vector<s_patch_write> select_ram_patch_writes(const std::filesystem::path& elf,
        const s_catalogue& catalogue, const s_data_patch_selection& selection);

    // Validate the exact typed RAM writes against a second ELF/ownership map.
    void validate_data_patch_writes(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, std::span<const s_patch_write> writes);

    // Caller holds the authenticated original-generation lock.
    // Returns exact runner plan bytes and source/selection identity.
    t_json prepare_data_patch(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const s_data_patch_selection& selection);
}
