#pragma once

#include "ps2_backend/sha256.h"

#include <string_view>

namespace ps2_backend::backend_detail
{
    inline std::string sha256_bytes(std::span<const std::uint8_t> bytes)
    {
        c_sha256 sha;
        sha.update(bytes);
        return sha.finish();
    }

    inline std::string sha256_text(std::string_view text)
    {
        return sha256_bytes(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
    }
}
