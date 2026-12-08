#pragma once

#include "backend_path_detail.h"

#include "backend_detail.h"

#include "ps2_backend/native_emit.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/live_miss.h"

#include <stdexcept>

namespace ps2_backend::native_activation_detail
{
    using ps2_backend::backend_detail::require;

    inline std::string utf8(const std::filesystem::path& path)
    {
        return backend_detail::native_path_utf8(path);
    }

    inline std::filesystem::path from_utf8(std::string_view text)
    {
        return backend_detail::path_from_utf8(text);
    }

    inline void verify_digest(const std::filesystem::path& path, const t_json& hash, const t_json& size)
    {
        const auto actual = digest_regular_file(path);
        require(hash == actual.sha256 && json_unsigned(size) == actual.size &&
            actual.size > 0, "generation artifact differs");
    }


    // Borrow the session's original generation inputs; never own or normalize
    // paths here. The original and canonical ELF paths remain explicit at
    // each call site. This aggregate conveys no authentication or lock proof.
    struct s_session_generation
    {
        const std::filesystem::path& metadata;
        const std::filesystem::path& recompiler;
        const std::filesystem::path& source;
        const std::filesystem::path& tools;
        const std::filesystem::path& compiler;
        const std::filesystem::path& emitter;
        const std::filesystem::path& cache;
        unsigned profile;
    };

    // Caller holds the shared IR lock and native active pointer lock.
    t_json select_native_generation_locked(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile,
        const std::optional<s_previous_batch>& candidate, bool stream_output = false,
        t_json* authenticated_inputs = nullptr, const t_json* verified_source = nullptr,
        bool allow_incremental = false);

    // Caller holds the canonical shared IR lock.
    t_json archive_native_inventory(const s_game_layout& layout,
        const std::filesystem::path& metadata, const t_json& inputs);

    bool incremental_validation_requested();

    struct s_replacement_prefix
    {
        s_live_prefix ir;
        std::filesystem::path directory;
        t_json receipt;
        std::string receipt_sha256;
    };


    // Caller holds the shared IR and active pointer locks. Any previous
    // replacement prefix is session-local and must be authenticated.
    t_json link_staged_miss_locked(const std::filesystem::path& elf,
        const std::filesystem::path& metadata, const std::filesystem::path& recompiler,
        const std::filesystem::path& source, const std::filesystem::path& tools,
        const std::filesystem::path& compiler, const std::filesystem::path& emitter,
        const std::filesystem::path& directory, unsigned profile, const std::filesystem::path& staged,
        std::string_view stage_sha256, const std::filesystem::path& output, unsigned workers,
        const s_replacement_prefix* previous = nullptr, bool stream_output = false);
}
