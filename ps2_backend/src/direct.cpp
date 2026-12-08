#include "direct_detail.h"
#include "ps2_backend/direct.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/session.h"
#include "ps2_backend/process.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/iop_catalogue.h"

#include <fstream>
#include <limits>

#include <charconv>
#include <iomanip>
#include <iostream>
#include <set>
#include <sstream>

#include <algorithm>
#include <span>
#include <iterator>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ps2_backend
{
    namespace
    {
        using direct_detail::path_text;
        using direct_detail::from_text;
        using direct_detail::diagnostic_leaf;
        using direct_detail::reserved_diagnostic;
        using direct_detail::output_identity;

        using direct_detail::tools;

        using direct_detail::packed_field;
        using direct_detail::validate_argument;
        using direct_detail::transport;

        struct s_runner_options
        {
            std::vector<std::string> arguments;
            std::string aspect = "4:3", scale = "1", upscale = "0", deinterlace = "0";
            std::filesystem::path aspect_file, deinterlace_file, memcard;
            std::uint64_t parent_hwnd{};
            bool help{};
        };

        s_runner_options parse_runner_options(std::span<const std::string> arguments, bool launch)
        {
            s_runner_options result;
            std::set<std::string> seen;
            std::size_t packed_size{};
            for (std::size_t i = 0; i < arguments.size(); ++i)
            {
                const auto& arg = arguments[i];
                if (arg.starts_with("--direct-arg="))
                {
                    const auto value = arg.substr(13);
                    validate_argument(value);
                    packed_size += packed_field(value).size();
                    if (result.arguments.size() == 256u || packed_size > 8192u)
                    {
                        throw std::runtime_error("Direct arguments exceed launcher limits");
                    }
                    result.arguments.push_back(value);
                    continue;
                }
                if (!seen.insert(arg).second)
                {
                    throw std::runtime_error("duplicate Direct runner option");
                }
                if (arg == "--direct-help")
                {
                    result.help = true;
                    continue;
                }
                if (!launch || ++i >= arguments.size())
                {
                    throw std::runtime_error("invalid Direct runner option");
                }
                const auto& value = arguments[i];
                validate_argument(value);
                if (arg == "--aspect")
                {
                    result.aspect = value;
                }
                else if (arg == "--scale")
                {
                    result.scale = value;
                }
                else if (arg == "--texture-upscale")
                {
                    result.upscale = value;
                }
                else if (arg == "--deinterlace")
                {
                    result.deinterlace = value;
                }
                else if (arg == "--aspect-file")
                {
                    result.aspect_file = from_text(value);
                }
                else if (arg == "--deinterlace-file")
                {
                    result.deinterlace_file = from_text(value);
                }
                else if (arg == "--memcard")
                {
                    result.memcard = from_text(value);
                }
                else if (arg == "--parent-hwnd")
                {
                    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result.parent_hwnd);
                    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || result.parent_hwnd == 0)
                    {
                        throw std::runtime_error("invalid Direct parent HWND");
                    }
                }
                else
                {
                    throw std::runtime_error("unknown Direct runner option");
                }
            }
            if (result.help)
            {
                result.arguments = {"--help"};
            }
            if (result.parent_hwnd != 0 && (result.help ||
                std::find(result.arguments.begin(), result.arguments.end(), "--gs-webgpu-window") == result.arguments.end()))
            {
                throw std::runtime_error("Direct embedding requires --gs-webgpu-window");
            }
            if (launch)
            {
                validate_presentation_options(result.aspect, result.scale, result.upscale, result.deinterlace);
            }
            return result;
        }

        std::filesystem::path resolve_runner(const std::filesystem::path& workspace,
                                             const std::filesystem::path& runner)
        {
            if (runner.empty())
            {
                throw std::runtime_error("choose an existing native runner executable");
            }
            const auto expanded = expand_current_user_path(path_text(runner));
            const auto executable = std::filesystem::canonical(workspace / expanded);
            if (!std::filesystem::is_regular_file(executable))
            {
                throw std::runtime_error("choose an existing native runner executable");
            }
            return executable;
        }

        std::string quote_preview(std::string_view arg)
        {
            // subprocess.list2cmdline / Windows CRT-compatible preview. Actual
            // process creation separately quotes the original literal argv.
            const bool quoted = arg.empty() || arg.find_first_of(" \t") != arg.npos;
            std::string result;
            if (quoted)
            {
                result.push_back('"');
            }
            std::size_t slashes{};
            for (const char ch : arg)
            {
                if (ch == '\\')
                {
                    ++slashes;
                    continue;
                }
                result.append(ch == '"' ? slashes * 2 + 1 : slashes, '\\');
                result.push_back(ch);
                slashes = 0;
            }
            result.append(quoted ? slashes * 2 : slashes, '\\');
            if (quoted)
            {
                result.push_back('"');
            }
            return result;
        }

    }

    static std::filesystem::path direct_build_directory(const t_json& plan)
    {
        auto build = from_text(json_text(plan.at("build")));
        const auto& configuration = json_text(plan.at("configuration"));
        if (configuration != "Release" && configuration != "Debug" &&
            configuration != "RelWithDebInfo" && configuration != "MinSizeRel")
        {
            throw std::runtime_error("invalid Direct build configuration");
        }
        const auto cache = build / "CMakeCache.txt";
        if (std::filesystem::is_regular_file(cache))
        {
            if (digest_regular_file(cache).size > 16u * 1024u * 1024u)
            {
                throw std::runtime_error("CMake cache exceeds Direct selection limit");
            }
            std::ifstream input(cache);
            if (!input)
            {
                throw std::runtime_error("cannot open Direct build configuration");
            }
            for (std::string line; std::getline(input, line);)
            {
                if (line.starts_with("CMAKE_CONFIGURATION_TYPES:"))
                {
                    build /= from_text(json_text(plan.at("configuration")));
                    break;
                }
            }
            if (input.bad())
            {
                throw std::runtime_error("cannot read Direct build configuration");
            }
        }
        return build;
    }

    static std::filesystem::path direct_build_executable(const std::filesystem::path& build,
        std::string_view name)
    {
        auto executable = build / name;
#ifdef _WIN32
        executable += ".exe";
#endif
        executable = std::filesystem::canonical(executable);
        (void)digest_regular_file(executable);
        return executable;
    }

    std::filesystem::path direct_build_recompiler(const t_json& plan)
    {
        return direct_build_executable(direct_build_directory(plan), "ee_recomp");
    }

    std::pair<std::filesystem::path, std::filesystem::path> direct_build_tools(const t_json& plan)
    {
        const auto build = direct_build_directory(plan);
        const auto recomp = direct_build_executable(build, "ee_recomp");
        const auto runner = direct_build_executable(build, "ee_game_runner");
        return {recomp, runner};
    }

    std::vector<std::string> direct_preparation_invocation(const std::filesystem::path& workspace,
        std::string_view tool, const std::filesystem::path& cli,
        const std::filesystem::path& compiler, const std::filesystem::path& session,
        std::span<const std::string> options)
    {
        const auto root = std::filesystem::canonical(workspace);
        const auto parsed = parse_runner_options(options, true);
        if (parsed.help || cli.empty() || compiler.empty() || session.empty())
        {
            throw std::runtime_error("native Direct requires LLVM CLI, Clang C++ driver and fresh session path");
        }
        const auto plan = direct_preparation_plan(root, tool, parsed.arguments);
        const auto [recomp, runner] = direct_build_tools(plan);
        const auto backend = std::filesystem::absolute(root / cli).lexically_normal();
        // Preserve clang++ spelling: resolving a symlink to clang changes
        // the driver mode on Linux.
        const auto driver = std::filesystem::absolute(root / compiler).lexically_normal();
        if (!std::filesystem::is_regular_file(backend) || !std::filesystem::is_regular_file(driver))
        {
            throw std::runtime_error("native Direct LLVM CLI or Clang C++ driver missing");
        }
        const auto dest = std::filesystem::absolute(root / session).lexically_normal();
        if (std::filesystem::exists(dest) || std::filesystem::is_symlink(std::filesystem::symlink_status(dest)))
        {
            throw std::runtime_error("native Direct session is not fresh");
        }
        std::vector<std::string> args{path_text(backend),
            tool == tools[0] ? "run-direct-boot-stream" : "run-direct-game-stream",
            path_text(root), path_text(recomp), path_text(root / "r5900"),
            path_text(root / "tools_r5900"), path_text(driver), path_text(runner),
            digest_regular_file(runner).sha256, path_text(dest)};
        args.insert(args.end(), options.begin(), options.end());
        return args;
    }

    std::string direct_preparation_preview(const std::filesystem::path& workspace,
        std::string_view tool, const std::filesystem::path& cli,
        const std::filesystem::path& compiler, const std::filesystem::path& session,
        std::span<const std::string> options)
    {
        std::string command;
        for (const auto& arg : direct_preparation_invocation(workspace, tool, cli, compiler, session, options))
        {
            if (!command.empty())
            {
                command += ' ';
            }
            command += quote_preview(arg);
        }
        return transport(std::vector<std::string>{command});
    }

    t_json plan_direct_preparation_session(const s_direct_preparation_request& request,
                                    const std::filesystem::path& session)
    {
        const auto options = parse_runner_options(request.options, true);
        if (options.help)
        {
            throw std::runtime_error("use native Direct game command help");
        }
        const bool boot = request.phase != e_direct_phase::game;
        const bool expansion = request.phase == e_direct_phase::boot_expansion;
        auto plan = direct_preparation_plan(request.workspace, boot ? tools[0] : tools[1], options.arguments);
        if (request.phase == e_direct_phase::boot_final && json_boolean(plan.at("quick_probe")))
        {
            throw std::runtime_error("Quick probe has no final replay");
        }
        if (expansion)
        {
            plan["max_dispatches"] = plan.at("expansion_dispatches");
        }
        else
        {
            plan["miss_budget"] = plan.at("final_miss_budget");
        }
        plan["phase"] = expansion ? "boot-expansion" : boot ? "boot-final" : "game";
        if (!plan.at("pending").empty())
        {
            throw std::runtime_error("native Direct preparation plan has pending features");
        }
        const auto root = std::filesystem::canonical(request.workspace);
        const auto dest = std::filesystem::absolute(session).lexically_normal();
        const auto elf = from_text(json_text(plan.at("elf")));
        const auto disc = from_text(json_text(plan.at("disc")));
        const auto build = from_text(json_text(plan.at("build")));
        const auto layout = inspect_game_layout(root, elf);
        const auto inside = [](const std::filesystem::path& path, const std::filesystem::path& parent)
        {
            const auto relative = path.lexically_relative(parent);
            return !relative.empty() && *relative.begin() != "..";
        };
        t_json targets = plan.at("outputs");
        if (targets.contains("--report"))
        {
            const auto report = json_text(targets.at("--report"));
            targets["--report.performance.csv"] = report + ".performance.csv";
            targets["--report.pc-profile.csv"] = report + ".pc-profile.csv";
        }
        if (targets.contains("--gs-webgpu-snapshot"))
        {
            const auto raw = from_text(json_text(targets.at("--gs-webgpu-snapshot")));
            auto leaf = raw.stem();
            leaf += "-display";
            leaf += raw.extension();
            targets["--gs-webgpu-snapshot.display"] = path_text(raw.parent_path() / leaf);
        }
        t_json previous = t_json::object();
        std::set<std::filesystem::path> seen;
        for (const auto& [name, value] : json_object(targets))
        {
            const auto path = from_text(json_text(value));
            if (!seen.insert(path).second || inside(path, dest) || inside(path, disc) ||
                inside(path, build) || inside(path, layout.history.parent_path()) ||
                (inside(path, root) && !inside(path, layout.runtime)) ||
                path == layout.runtime / "elf-identity.json" ||
                path == layout.runtime / ".native-direct-outputs.lock")
            {
                throw std::runtime_error("Direct diagnostic destination overlaps protected inputs");
            }
            const auto identity = output_identity(path);
            if (!identity.is_null() && !reserved_diagnostic(name, path, layout.runtime))
            {
                throw std::runtime_error("existing noncanonical Direct diagnostic destination");
            }
            previous[name] = identity;
        }
        auto env = t_options{{"EE_WEBGPU_ASPECT", options.aspect}, {"PS2_SCALE", options.scale},
            {"PS2_TEXTURE_UPSCALE", options.upscale}, {"EE_WEBGPU_DEINTERLACE", options.deinterlace},
            {"PS2_LAUNCHER_LIVE_PROGRESS", "1"}, {"PS2_NATIVE_LAUNCHER_PROGRESS", "1"}};
        if (!expansion && !options.aspect_file.empty())
        {
            env["EE_WEBGPU_ASPECT_FILE"] = presentation_input_path(root, options.aspect_file, false);
        }
        if (!expansion && !options.deinterlace_file.empty())
        {
            env["EE_WEBGPU_DEINTERLACE_FILE"] = presentation_input_path(root, options.deinterlace_file, false);
        }
        if (!options.memcard.empty())
        {
            env["PS2_MEMCARD"] = presentation_input_path(root, options.memcard, true);
        }
        if (!expansion && options.parent_hwnd != 0)
        {
            env["PS2_GS_PARENT_HWND"] = std::to_string(options.parent_hwnd);
        }
        t_json staged = t_json::object();
        std::vector<std::string> arguments;
        t_json inputs = t_json::object();
        for (const auto& item : json_array(plan.at(expansion ? "expansion_arguments" : "final_arguments")))
        {
            const auto& arg = json_text(item);
            const auto equals = arg.find('=');
            const auto name = arg.substr(0, equals);
            if (plan.at("outputs").contains(name))
            {
                const auto leaf = diagnostic_leaf(name);
                if (leaf.empty())
                {
                    throw std::runtime_error("unknown Direct diagnostic output");
                }
                staged[name] = leaf;
                arguments.push_back(name + "=" + path_text(dest / leaf));
                if (name == "--report")
                {
                    for (const char* sidecar : {"--report.performance.csv", "--report.pc-profile.csv"})
                    {
                        staged[sidecar] = diagnostic_leaf(sidecar);
                    }
                }
                else if (name == "--gs-webgpu-snapshot")
                {
                    staged["--gs-webgpu-snapshot.display"] = diagnostic_leaf("--gs-webgpu-snapshot.display");
                }
            }
            else
            {
                arguments.push_back(arg);
                if (name == "--iop-irx" || name == "--kernel-ram")
                {
                    const auto path = from_text(arg.substr(equals + 1));
                    inputs[path_text(path)] = digest_regular_file(path).sha256;
                }
            }
        }
        if (!json_boolean(plan.at("link_only")) && !staged.contains("--report"))
        {
            arguments.push_back("--report=" + path_text(dest / "runner-report.json"));
        }
        for (const auto& [name, value] : json_object(targets))
        {
            (void)name;
            const auto& target = json_text(value);
            if (inputs.contains(target))
            {
                throw std::runtime_error("Direct output overlaps a bootstrap input");
            }
            for (const char* key : {"PS2_MEMCARD", "EE_WEBGPU_ASPECT_FILE", "EE_WEBGPU_DEINTERLACE_FILE"})
            {
                const auto found = env.find(key);
                if (found != env.end() && from_text(found->second) == from_text(target))
                {
                    throw std::runtime_error("Direct output overlaps a presentation or memory card input");
                }
            }
        }
        plan["diagnostic_targets"] = targets;
        plan["diagnostic_previous"] = previous;
        plan["diagnostic_runtime"] = path_text(layout.runtime);
        plan["session_arguments"] = arguments;
        plan["session_environment"] = env;
        plan["staged_outputs"] = staged;
        plan["input_hashes"] = inputs;
        return plan;
    }

    std::string direct_runner_preview(const std::filesystem::path& workspace,
                                      const std::filesystem::path& runner,
                                      std::span<const std::string> arguments)
    {
        const auto options = parse_runner_options(arguments, false);
        std::string command = quote_preview(path_text(resolve_runner(workspace, runner)));
        for (const auto& arg : options.arguments)
        {
            command += " " + quote_preview(arg);
        }
        return transport(std::vector<std::string>{command});
    }

    int direct_runner_launch(const std::filesystem::path& workspace,
                             const std::filesystem::path& runner,
                             const std::filesystem::path& session_root,
                             std::span<const std::string> arguments)
    {
        const auto options = parse_runner_options(arguments, true);
        const auto root = std::filesystem::canonical(workspace);
        s_process_request request;
        request.executable = resolve_runner(root, runner);
        request.working_directory = root;
        request.arguments = options.arguments;
        request.environment = {{"EE_WEBGPU_ASPECT", options.aspect}, {"PS2_SCALE", options.scale},
            {"PS2_TEXTURE_UPSCALE", options.upscale}, {"EE_WEBGPU_DEINTERLACE", options.deinterlace},
            {"PS2_LAUNCHER_LIVE_PROGRESS", "1"}, {"PS2_NATIVE_LAUNCHER_PROGRESS", "1"}};
        if (!options.aspect_file.empty())
        {
            request.environment["EE_WEBGPU_ASPECT_FILE"] = presentation_input_path(root, options.aspect_file, false);
        }
        if (!options.deinterlace_file.empty())
        {
            request.environment["EE_WEBGPU_DEINTERLACE_FILE"] = presentation_input_path(root, options.deinterlace_file, false);
        }
        if (!options.help && !options.memcard.empty())
        {
            request.environment["PS2_MEMCARD"] = presentation_input_path(root, options.memcard, true);
        }
        if (options.parent_hwnd != 0)
        {
            request.environment["PS2_GS_PARENT_HWND"] = std::to_string(options.parent_hwnd);
        }
        const auto parent = std::filesystem::canonical(root / session_root);
        if (!std::filesystem::is_directory(parent))
        {
            throw std::runtime_error("Direct session root is not a directory");
        }
        for (unsigned i = 1; i <= 4096u; ++i)
        {
            const auto candidate = parent / ("direct-" + std::to_string(i));
            if (std::filesystem::create_directory(candidate))
            {
                request.log = candidate / "runner.log";
                break;
            }
        }
        if (request.log.empty())
        {
            throw std::runtime_error("Direct session directory limit reached");
        }
        request.relay_output = true;
        std::cout << "Native launcher: "
                  << (options.parent_hwnd != 0 ? "embedded parent HWND=" + std::to_string(options.parent_hwnd) :
                      "separate game window") << '\n'
                  << "Native backend: Executing guest\n" << std::flush;
        const auto result = supervise_process(request);
        std::ostringstream status;
        status << "Native launcher: supervisor exited " << result.exit_code << " (0x"
               << std::uppercase << std::hex << std::setw(8) << std::setfill('0') << result.exit_code << ")\n";
        std::cout << status.str() << std::flush;
        return static_cast<int>(result.exit_code);
    }


}
