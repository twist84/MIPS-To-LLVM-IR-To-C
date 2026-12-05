#pragma once

#include "ps2_backend/layout.h"
#include "ps2_backend/options.h"

#include <optional>

namespace ps2_backend
{
    struct s_session_request
    {
        std::filesystem::path workspace, disc, bridge;
        std::string speed = "100";
        std::optional<std::uint64_t> parent_hwnd;
        t_options runtime;
    };

    struct s_unpatched_plan
    {
        s_session_options session;
        std::vector<std::filesystem::path> output_directories;
    };

    // Read-only planning. The execution layer must revalidate before launch,
    // clear inherited runtime variables, and prepare the listed directories.
    s_unpatched_plan plan_unpatched_session(const s_session_request& request);
    std::string unpatched_plan_json(const s_unpatched_plan& plan);
}
