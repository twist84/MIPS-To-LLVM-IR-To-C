#pragma once

#include "ps2_backend/options.h"

#include <filesystem>
#include <functional>
#include <optional>

namespace ps2_backend
{
    struct s_process_request
    {
        std::filesystem::path executable, working_directory, log;
        std::vector<std::string> arguments;
        t_options environment;
        std::uint32_t timeout_ms{}; // zero: unlimited
        std::optional<std::filesystem::path> shared_metadata;
        // Called on the supervisor thread while the child is alive.
        // Exceptions terminate and reap the owned child before propagating.
        std::function<void()> on_poll;
        // Optional incremental relay to stdout, without changing the
        // authoritative child log or the existing poll callback.
        bool relay_output = false;
    };

    struct s_process_result
    {
        std::uint32_t exit_code{};
        bool timed_out{};
    };

    // Synchronous ownership of a child session. Never invokes a shell.
    // The caller supplies the executable; this is not cache admission.
    s_process_result supervise_process(const s_process_request& request);
}
