#include "standalone_cli_detail.h"
#include "backend_path_detail.h"
#include "ps2_backend/settings.h"
#include "ps2_backend/direct.h"
#include "ps2_backend/session.h"
#include "ps2_backend/options.h"
#include "ps2_backend/process.h"
#include "ps2_backend/inventory.h"

#include <charconv>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace ps2_backend::standalone_cli_detail
{
    int migrate_settings(const std::filesystem::path& command, t_cli_char** argv)
    {
        const auto saved = ps2_backend::read_manifest(argv[3]);
        const auto values = ps2_backend::migrate_legacy_settings(saved, argv[2]);
        if (command == "migrate-settings")
        {
            std::cout << ps2_backend::options_json(values) << '\n';
        }
        else
        {
            std::cout << ps2_backend::settings_transport(values);
        }
        return std::cout ? 0 : 1;
    }

    int direct_help(t_cli_char** argv)
    {
        std::cout << ps2_backend::direct_preparation_help(utf8_argument(argv[2]));
        return std::cout ? 0 : 1;
    }

    int direct_preview(int argc, t_cli_char** argv)
    {
        std::vector<std::string> args;
        for (int i = 7; i < argc; ++i)
        {
            args.push_back(utf8_argument(argv[i]));
        }
        std::cout << ps2_backend::direct_preparation_preview(argv[2], utf8_argument(argv[3]),
            argv[4], argv[5], argv[6], args);
        return std::cout ? 0 : 1;
    }

    int direct_plan(int argc, t_cli_char** argv)
    {
        std::vector<std::string> args;
        for (int i = 4; i < argc; ++i)
        {
            args.push_back(utf8_argument(argv[i]));
        }
        std::cout << ps2_backend::direct_preparation_plan(argv[2], utf8_argument(argv[3]), args).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int direct_runner(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        const bool launch = command == "direct-runner-launch";
        std::vector<std::string> args;
        for (int i = launch ? 5 : 4; i < argc; ++i)
        {
            args.push_back(utf8_argument(argv[i]));
        }
        if (launch)
        {
            return ps2_backend::direct_runner_launch(argv[2], argv[3], argv[4], args);
        }
        std::cout << ps2_backend::direct_runner_preview(argv[2], argv[3], args);
        return std::cout ? 0 : 1;
    }

    int direct_options(t_cli_char** argv)
    {
        std::cout << ps2_backend::direct_options_transport(utf8_argument(argv[2]));
        return std::cout ? 0 : 1;
    }

    int direct_defaults(t_cli_char** argv)
    {
        std::cout << ps2_backend::direct_defaults_transport(argv[2], argv[3], utf8_argument(argv[4]));
        return std::cout ? 0 : 1;
    }

    int supervise(t_cli_char** argv)
    {
        const auto manifest = ps2_backend::read_manifest(argv[2]);
        const auto path = [](const ps2_backend::t_json& value)
        {
            const auto& text = ps2_backend::json_text(value);
            if (text.empty() || text.find('\0') != text.npos)
            {
                throw std::runtime_error("invalid process path");
            }
            return ps2_backend::backend_detail::path_from_utf8(text);
        };
        ps2_backend::s_process_request request;
        request.executable = path(manifest.at("executable"));
        request.working_directory = path(manifest.at("working_directory"));
        request.log = path(manifest.at("log"));
        for (const auto& value : ps2_backend::json_array(manifest.at("arguments")))
        {
            request.arguments.push_back(ps2_backend::json_text(value));
        }
        for (const auto& [key, value] : ps2_backend::json_object(manifest.at("environment")))
        {
            request.environment.emplace(key, ps2_backend::json_text(value));
        }
        const auto timeout = ps2_backend::json_unsigned(manifest.at("timeout_ms"));
        if (timeout > 86400000u)
        {
            throw std::runtime_error("process timeout exceeds one day");
        }
        request.timeout_ms = static_cast<std::uint32_t>(timeout);
        if (manifest.contains("shared_metadata"))
        {
            request.shared_metadata = path(manifest.at("shared_metadata"));
        }
        if (manifest.contains("relay_output"))
        {
            request.relay_output = ps2_backend::json_boolean(manifest.at("relay_output"));
        }
        const auto result = ps2_backend::supervise_process(request);
        if (request.relay_output)
        {
            std::cerr << ps2_backend::t_json{{"exit_code", result.exit_code},
                {"timed_out", result.timed_out}, {"runtime_launch_allowed", false}}.dump() << '\n';
            return std::cout && std::cerr ? 0 : 1;
        }
        std::cout << ps2_backend::t_json{{"exit_code", result.exit_code},
            {"timed_out", result.timed_out}, {"runtime_launch_allowed", false}}.dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int native_replay_plan(t_cli_char** argv)
    {
        const auto request = ps2_backend::read_native_replay_request(argv[2], argv[3],
            ps2_backend::read_manifest(argv[5]));
        std::cout << ps2_backend::native_replay_plan_json(
            ps2_backend::plan_native_replay(request, argv[4])).dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int session_plan(int argc, t_cli_char** argv)
    {
        ps2_backend::s_session_request request;
        request.workspace = argv[2];
        request.disc = argv[3];
        if (utf8_argument(argv[4]) != "-")
        {
            request.bridge = argv[4];
        }
        request.speed = utf8_argument(argv[5]);
        const auto hwnd = utf8_argument(argv[6]);
        if (hwnd != "-")
        {
            std::uint64_t value{};
            const auto parsed = std::from_chars(hwnd.data(), hwnd.data() + hwnd.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != hwnd.data() + hwnd.size())
            {
                throw std::runtime_error("invalid parent HWND");
            }
            request.parent_hwnd = value;
        }
        std::vector<std::string> args;
        for (int i = 7; i < argc; ++i)
        {
            args.push_back(utf8_argument(argv[i]));
        }
        request.runtime = ps2_backend::parse_runtime_options(args);
        std::cout << ps2_backend::unpatched_plan_json(ps2_backend::plan_unpatched_session(request)) << '\n';
        return std::cout ? 0 : 1;
    }

    int runtime_options(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        std::vector<std::string> args;
        for (int i = 2; i < argc; ++i)
        {
            args.push_back(utf8_argument(argv[i]));
        }
        const auto options = ps2_backend::parse_runtime_options(args);
        std::cout << (command == "runtime-options" ? ps2_backend::options_json(options) :
            ps2_backend::session_options_json(ps2_backend::plan_session_core(options))) << '\n';
        return std::cout ? 0 : 1;
    }

    int toggle_fields(t_cli_char** argv)
    {
        const auto fields = ps2_backend::parse_hybrid_fields(utf8_argument(argv[2]));
        std::cout << '[';
        for (std::size_t i = 0; i < fields.size(); ++i)
        {
            std::cout << (i == 0 ? "" : ",") << fields[i];
        }
        std::cout << "]\n";
        return std::cout ? 0 : 1;
    }

    int pad_script(t_cli_char** argv)
    {
        std::cout << ps2_backend::options_json({{"script", ps2_backend::validate_pad_script(
            utf8_argument(argv[2]))}}) << '\n';
        return std::cout ? 0 : 1;
    }
}
