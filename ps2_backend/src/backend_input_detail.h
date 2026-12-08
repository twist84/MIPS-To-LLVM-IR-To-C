#pragma once

#include "backend_detail.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ps2_backend::backend_detail
{
    struct s_authenticated_input
    {
        std::vector<std::uint8_t> bytes;
        std::string sha256;

        std::string_view text() const
        {
            return {bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()), bytes.size()};
        }
    };

    // Bind the parsed bytes to the initial regular-file digest. Callers
    // retain their own closing rechecks and format-specific admission.
    inline s_authenticated_input read_authenticated_input(const std::filesystem::path& path,
        const char* message)
    {
        auto before = digest_regular_file(path);
        auto bytes = read_elf_bytes(path);
        c_sha256 sha;
        sha.update(bytes);
        require(before.size == bytes.size() && before.sha256 == sha.finish(), message);
        return {std::move(bytes), std::move(before.sha256)};
    }
}
