#pragma once

#include "ps2_backend/session.h"
#include "ps2_backend/inventory.h"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace launcher
{
    inline std::string native_path_utf8(const std::filesystem::path& path)
    {
        const auto value = path.u8string();
        return std::string(value.begin(), value.end());
    }

    struct s_native_launch
    {
        std::filesystem::path cli, workspace, disc, recompiler, compiler, runner, session, settings;
        unsigned profile{}, workers{}, miss_budget{};
        std::string runner_hash;
    };

    inline std::vector<std::string> native_replay_arguments(const s_native_launch& launch)
    {
        if (launch.profile > 5u || launch.workers == 0 || launch.workers > 64u ||
            launch.miss_budget > 128u || !ps2_backend::valid_sha256(launch.runner_hash))
        {
            throw std::runtime_error("invalid native replay toolchain or limits");
        }
        for (const auto* path : {&launch.cli, &launch.workspace, &launch.disc, &launch.recompiler,
            &launch.compiler, &launch.runner, &launch.session, &launch.settings})
        {
            if (path->empty() || !path->is_absolute())
            {
                throw std::runtime_error("native replay requires explicit absolute paths");
            }
        }
        return {native_path_utf8(launch.cli), "run-disc-session-stream",
            native_path_utf8(launch.workspace), native_path_utf8(launch.disc),
            native_path_utf8(launch.recompiler), native_path_utf8(launch.workspace / "r5900"),
            native_path_utf8(launch.workspace / "tools_r5900"), native_path_utf8(launch.compiler),
            std::to_string(launch.profile), std::to_string(launch.workers),
            native_path_utf8(launch.runner), launch.runner_hash,
            native_path_utf8(launch.session), native_path_utf8(launch.settings),
            std::to_string(launch.miss_budget)};
    }
}
