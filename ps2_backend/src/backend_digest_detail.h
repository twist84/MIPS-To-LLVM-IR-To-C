#pragma once

#include "ps2_backend/sha256.h"

#include <string_view>

namespace ps2_backend::backend_detail
{
    inline std::string sha256_text(std::string_view text)
    {
        c_sha256 sha;
        sha.update(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
        return sha.finish();
    }
}
