#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ps2_backend
{
    inline constexpr std::uint32_t ee_ram_size = 32u * 1024u * 1024u;

    struct s_patch_write
    {
        unsigned timing{};
        std::uint32_t address{}, value{};
        std::size_t line{};
        unsigned width{};
    };

    struct s_patch_group
    {
        std::string name;
        std::map<std::string, std::string> metadata;
        std::vector<s_patch_write> writes;
    };

    struct s_patch_file
    {
        std::string gametitle;
        std::vector<s_patch_group> groups;
        std::string sha256;
    };

    // Strict read-only PNACH subset. Parsing or selection never applies writes.
    s_patch_file parse_pnach(std::string_view bytes);
    s_patch_file read_pnach(const std::filesystem::path& path);
    std::optional<std::filesystem::path> discover_pnach(const std::filesystem::path& directory,
                                                      std::string_view crc);
    std::vector<s_patch_write> select_groups(const s_patch_file& patch,
                                            std::span<const std::string> names);
    std::string patch_json(const s_patch_file& patch);
    std::string patch_writes_json(std::span<const s_patch_write> writes);
}
