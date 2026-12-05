#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace ps2_backend
{
    struct s_elf_identity
    {
        std::string key;
        std::string crc;
        std::string sha256;
        std::uint64_t size{};
    };

    struct s_game_layout
    {
        s_elf_identity identity;
        std::filesystem::path generated, runtime, ee, history;
    };

    s_elf_identity game_identity(const std::filesystem::path& elf);
    std::string identity_json(const s_elf_identity& identity);
    // Read-only inspection of both legacy identity markers. A missing marker
    // is not proof of ownership. Never claim or change existing directories.
    s_game_layout inspect_game_layout(const std::filesystem::path& workspace,
                                     const std::filesystem::path& elf);
}
