#pragma once

#include "ps2_backend/settings.h"

#include <utility>

namespace ps2_backend
{
    // Existing Direct transport and defaults, independently of launch execution.
    std::string direct_options_transport(std::string_view tool);
    std::string direct_defaults_transport(const std::filesystem::path& workspace,
                                          const std::filesystem::path& disc,
                                          std::string_view tool);
    // Read-only legacy Boot session / Game runner argument partition. Only
    // canonical BOOT2, full discovery and bounded native expansion are admitted.
    // Pending features are explicit; the plan is not a launch receipt.
    t_json direct_preparation_plan(const std::filesystem::path& workspace, std::string_view tool,
                                  std::span<const std::string> arguments);

    // Shared single/multi-config selection. Maintenance requires only the recompiler;
    // execution additionally requires the runner.
    std::filesystem::path direct_build_recompiler(const t_json& plan);
    std::pair<std::filesystem::path, std::filesystem::path> direct_build_tools(const t_json& plan);
    std::vector<std::string> direct_preparation_invocation(const std::filesystem::path& workspace,
        std::string_view tool, const std::filesystem::path& cli,
        const std::filesystem::path& compiler, const std::filesystem::path& session,
        std::span<const std::string> options);
    std::string direct_preparation_preview(const std::filesystem::path& workspace,
        std::string_view tool, const std::filesystem::path& cli,
        const std::filesystem::path& compiler, const std::filesystem::path& session,
        std::span<const std::string> options);
    std::string direct_preparation_help(std::string_view tool);

    enum class e_direct_phase
    {
        game, boot_expansion, boot_final
    };

    struct s_direct_preparation_request
    {
        std::filesystem::path workspace;
        e_direct_phase phase = e_direct_phase::game;
        // Existing launcher transport: literal --direct-arg=VALUE plus
        // validated presentation settings, never an arbitrary environment.
        std::vector<std::string> options;
    };

    // Reparse and validate the original request. Stage all diagnostic writes
    // in the fresh session, then publish explicitly requested fresh outputs.
    t_json plan_direct_preparation_session(const s_direct_preparation_request& request,
                                    const std::filesystem::path& session);
    t_json publish_direct_preparation_outputs(const t_json& plan,
                                       const std::filesystem::path& session);

    // Explicit caller-selected runner only; these commands do not authenticate
    // or admit a translation cache. No shell, Python driver or implicit compile.
    std::string direct_runner_preview(const std::filesystem::path& workspace,
                                      const std::filesystem::path& runner,
                                      std::span<const std::string> arguments);
    int direct_runner_launch(const std::filesystem::path& workspace,
                             const std::filesystem::path& runner,
                             const std::filesystem::path& session_root,
                             std::span<const std::string> arguments);
    void migrate_direct_settings(const t_json& saved, t_options& values,
                                 const std::filesystem::path& workspace);
}
