#pragma once

#include "ps2_backend/json.h"

#include <filesystem>
#include <stdexcept>
#include <string>

namespace ps2_backend::native_cli_detail
{
#ifdef _WIN32
    using t_cli_char = wchar_t;
#else
    using t_cli_char = char;
#endif

    // Domain names carry the existing inclusive CLI limits. Keep the
    // parser's exact error distinctions and digit evaluation order.
    enum class e_numeric_limit : unsigned
    {
        profile = 5,
        workers = 64,
        miss_budget = 128,
        timeout_ms = 86400000u,
        max_dispatches = 1000000000u,
        checkpoint_bytes = 1024u * 1024u * 1024u,
        live_mask = 0xffffffffu
    };

    template <typename Char>
    unsigned parse_number(const Char* raw, e_numeric_limit limit)
    {
        const auto maximum = static_cast<unsigned>(limit);
        const auto text = std::filesystem::path(raw).u8string();
        unsigned number{};
        for (const auto ch : text)
        {
            if (ch < u8'0' || ch > u8'9' || number > maximum / 10)
            {
                throw std::runtime_error("invalid numeric argument");
            }
            number = number * 10 + static_cast<unsigned>(ch - u8'0');
            if (number > maximum)
            {
                throw std::runtime_error("numeric argument exceeds limit");
            }
        }
        if (text.empty())
        {
            throw std::runtime_error("empty numeric argument");
        }
        return number;
    }

    template <typename Char>
    std::string argument_text(const Char* arg)
    {
        const auto raw = std::filesystem::path(arg).u8string();
        return std::string(reinterpret_cast<const char*>(raw.data()), raw.size());
    }

    template <typename Char>
    ps2_backend::t_json build_selection(const std::filesystem::path& workspace,
        const Char* build_arg, const Char* config_arg)
    {
        const auto build = std::filesystem::absolute(workspace / build_arg).lexically_normal();
        const auto build_text = build.u8string();
        return {{"build", std::string(build_text.begin(), build_text.end())},
            {"configuration", argument_text(config_arg)}};
    }

    int probe_ntfs(t_cli_char** argv);
    int probe_ntfs_inventory(int argc, t_cli_char** argv);

    int build_vu1_static(int argc, t_cli_char** argv);
    int build_iop_aot(t_cli_char** argv);
    int native_target();
    int verify_ir(t_cli_char** argv);
    int emit_one(t_cli_char** argv);
    int emit_batch(int argc, t_cli_char** argv);
    int link_batch(int argc, t_cli_char** argv);
    int prepare_disc(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int prepare_generation(t_cli_char** argv);
    int activate_generation(int argc, t_cli_char** argv);
    int reconstruct_ir_backup(t_cli_char** argv);
    int reconstruct_known_ir(t_cli_char** argv);
    int recover_append(t_cli_char** argv);
    int stage_miss(t_cli_char** argv);
    int link_miss(t_cli_char** argv);

    int run_direct(const std::filesystem::path& command, int argc, t_cli_char** argv);
    // Borrow native argument storage for the duration of one synchronous session.
    // No eager conversion, canonicalization or validation of direct arguments.
    struct s_disc_session_arguments
    {
        const t_cli_char* emitter;
        const t_cli_char* workspace;
        const t_cli_char* disc;
        const t_cli_char* recompiler;
        const t_cli_char* source;
        const t_cli_char* tools;
        const t_cli_char* compiler;
        const t_cli_char* profile;
        const t_cli_char* workers;
        const t_cli_char* runner;
        const t_cli_char* runner_hash;
        const t_cli_char* session;
        const t_cli_char* settings;
        const t_cli_char* miss_budget;
    };

    int run_disc_session(bool stream_output, const s_disc_session_arguments& arguments);
    int run_disc_config(const std::filesystem::path& command, t_cli_char** argv);
    int run_active(const std::filesystem::path& command, int argc, t_cli_char** argv);
    int run_active_patch(const std::filesystem::path& command, int argc, t_cli_char** argv);
}
