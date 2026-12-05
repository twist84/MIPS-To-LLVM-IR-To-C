#pragma once

#include "ps2_backend/live_miss.h"

namespace ps2_backend
{
    // Caller owns the shared IR lock. Prepare an immutable recovery journal,
    // then finish the append. No existing IR module is ever replaced.
    t_json publish_live_append(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const s_live_prefix& prefix);

    // Complete a previously prepared journal under the shared IR lock.
    t_json recover_live_append(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        std::string_view journal_sha256);
}
