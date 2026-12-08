#include "native_cli_detail.h"
#include "backend_path_detail.h"
#include "ps2_backend/native_emit.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/native_iop.h"

#include <algorithm>
#include <exception>
#include <fstream>
#include <iostream>
#include <optional>
#include <string_view>
#include <vector>

namespace ps2_backend::native_cli_detail
{
    int run_direct(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        const bool stream = command == "run-direct-game-stream" || command == "run-direct-boot-stream";
        ps2_backend::s_direct_preparation_request request;
        request.workspace = argv[2];
        if (command == "run-direct-boot" || command == "run-direct-boot-stream")
        {
            request.phase = ps2_backend::e_direct_phase::boot_expansion;
        }
        for (int i = 10; i < argc; ++i)
        {
            const auto value = std::filesystem::path(argv[i]).u8string();
            request.options.emplace_back(reinterpret_cast<const char*>(value.data()), value.size());
        }
        const auto hash = std::filesystem::path(argv[8]).u8string();
        const auto result = ps2_backend::run_direct_preparation(request, argv[3], argv[4], argv[5], argv[6],
            std::filesystem::canonical(argv[0]), argv[7],
            std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()), argv[9], stream);
        if (stream)
        {
            const auto code = ps2_backend::json_unsigned(result.at("exit_code"));
            const auto timed_out = ps2_backend::json_boolean(result.at("timed_out"));
            std::cout << "Native launcher: supervisor exited " << code
                << (timed_out ? " (timeout)" : "") << std::endl;
            return timed_out || code > 255u || !std::cout ? 1 : static_cast<int>(code);
        }
        std::cout << result.dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int run_disc_config(const std::filesystem::path& command, t_cli_char** argv)
    {
        // Resolve the same tools and runner digest as the previous adapter.
        // Retain filesystem native spelling for every configured argument;
        // the typed session borrows these paths until it returns.
        const auto workspace = std::filesystem::canonical(argv[2]);
        const auto [recompiler, runner] = ps2_backend::direct_build_tools(
            build_selection(workspace, argv[4], argv[5]));
        const auto runner_hash = ps2_backend::digest_regular_file(runner).sha256;
        const std::filesystem::path emitter(argv[0]);
        const std::filesystem::path disc(argv[3]);
        const std::filesystem::path source(argv[6]);
        const std::filesystem::path tools(argv[7]);
        const std::filesystem::path compiler(argv[8]);
        const std::filesystem::path profile(argv[11]);
        const std::filesystem::path workers(argv[12]);
        const std::filesystem::path hash(runner_hash);
        const std::filesystem::path session(argv[9]);
        const std::filesystem::path settings(argv[10]);
        const std::filesystem::path miss_budget(argv[13]);
        return run_disc_session(command == "run-disc-config-stream", {
            .emitter = emitter.c_str(),
            .workspace = workspace.c_str(),
            .disc = disc.c_str(),
            .recompiler = recompiler.c_str(),
            .source = source.c_str(),
            .tools = tools.c_str(),
            .compiler = compiler.c_str(),
            .profile = profile.c_str(),
            .workers = workers.c_str(),
            .runner = runner.c_str(),
            .runner_hash = hash.c_str(),
            .session = session.c_str(),
            .settings = settings.c_str(),
            .miss_budget = miss_budget.c_str()
        });
    }

    int run_disc_session(bool stream_output, const s_disc_session_arguments& arguments)
    {
        auto replay = ps2_backend::read_native_replay_request(arguments.workspace, arguments.disc,
            ps2_backend::read_manifest(arguments.settings));
        auto plan = ps2_backend::plan_native_replay(replay, arguments.session);
        const bool automatic = plan.automatic_pending;
        std::optional<ps2_backend::s_native_replay_plan> warm_plan;
        if (automatic)
        {
            auto warm = replay;
            warm.session.runtime["session_mode"] = "Quick probe";
            warm_plan = ps2_backend::plan_native_replay(warm, arguments.session);
        }
        const auto profile = std::filesystem::path(arguments.profile) == "auto" ?
            (replay.p40 ? 5u : 0u) : parse_number(arguments.profile, e_numeric_limit::profile);
        if (replay.p40 && profile != 5)
        {
            throw std::runtime_error("native P40 requires SDK profile 5");
        }
        const auto workers = parse_number(arguments.workers, e_numeric_limit::workers);
        const auto requested_budget = parse_number(arguments.miss_budget, e_numeric_limit::miss_budget);
        if (plan.matched)
        {
            // Both profiles are fixed by the paired experiment,
            // regardless of the saved single-session pad settings.
            replay.session.runtime["pad_profile"] = "Neutral";
            plan = ps2_backend::plan_native_replay(replay, arguments.session);
        }
        const auto& patch = plan.patch;
        if (!plan.orc_bridge.empty() && requested_budget == 0)
        {
            throw std::runtime_error("unpatched ORC requires a positive bounded discovery budget");
        }
        std::optional<ps2_backend::s_orc_bridge> bridge;
        if (patch && !patch->bridge.empty())
        {
            bridge = ps2_backend::s_orc_bridge{patch->bridge, patch->bridge_sha256};
        }
        if (patch && requested_budget != 0 && (!bridge || patch->live ||
            !patch->code_toggle_fields.empty() || !patch->ram_toggle_fields.empty()))
        {
            throw std::runtime_error("native patched discovery requires Hybrid JIT without live or scheduled group control");
        }
        const auto emitter = std::filesystem::canonical(arguments.emitter);
        std::filesystem::path iop_lifter;
        std::string iop_lifter_hash;
        if (!plan.iop_build_out.empty())
        {
#ifdef _WIN32
            constexpr const char* iop_name = "iop_recomp.exe";
#else
            constexpr const char* iop_name = "iop_recomp";
#endif
            // The capture builder must come from the same selected
            // native host build as the EE recompiler.
            iop_lifter = std::filesystem::canonical(
                std::filesystem::canonical(arguments.recompiler).parent_path() / iop_name);
            iop_lifter_hash = ps2_backend::digest_regular_file(iop_lifter).sha256;
        }
        if (plan.recover)
        {
            const auto dest = std::filesystem::absolute(arguments.session).lexically_normal();
            if (!std::filesystem::is_directory(dest.parent_path()) ||
                std::filesystem::canonical(dest.parent_path()) != dest.parent_path() ||
                std::filesystem::exists(dest) ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(dest)))
            {
                throw std::runtime_error("recovery evidence directory must be fresh");
            }
            const auto prepared = ps2_backend::prepare_disc_generation(arguments.workspace, plan.disc, arguments.recompiler,
                arguments.source, arguments.tools, arguments.compiler, emitter, profile, workers, plan.timeout_ms,
                stream_output, true, true);
            if (!std::filesystem::create_directory(dest))
            {
                throw std::runtime_error("recovery evidence directory already exists");
            }
            const auto pending = dest / "recovery.json.tmp";
            std::ofstream output(pending, std::ios::binary);
            output << prepared.dump(2) << '\n';
            output.close();
            if (!output)
            {
                throw std::runtime_error("recovery evidence write failed");
            }
            std::filesystem::rename(pending, dest / "recovery.json");
            if (stream_output)
            {
                std::cout << "Native backend: cache recovery complete; authenticated guest IR ready" << std::endl;
            }
            else
            {
                std::cout << prepared.dump() << '\n';
            }
            return std::cout ? 0 : 1;
        }
        const auto runner = std::filesystem::absolute(arguments.runner).lexically_normal();
        const auto raw_hash = std::filesystem::path(arguments.runner_hash).u8string();
        const std::string hash(reinterpret_cast<const char*>(raw_hash.data()), raw_hash.size());
        if (!ps2_backend::valid_sha256(hash) ||
            ps2_backend::digest_regular_file(runner).sha256 != hash)
        {
            throw std::runtime_error("native replay runner digest differs");
        }
        auto prepared = ps2_backend::prepare_disc_generation(arguments.workspace, plan.disc, arguments.recompiler,
            arguments.source, arguments.tools, arguments.compiler, emitter, profile, workers, plan.timeout_ms, stream_output,
            plan.matched, false, false, false, !automatic && !plan.matched && !plan.quick_probe);
        const auto path = [&](const char* key)
        {
            const auto& value = ps2_backend::json_text(prepared.at(key));
            return ps2_backend::backend_detail::path_from_utf8(value);
        };
        if (path("elf") != plan.elf || ps2_backend::plan_native_replay(replay, arguments.session) != plan)
        {
            throw std::runtime_error("native replay settings or boot changed during preparation");
        }
        if (automatic)
        {
            const bool warm = ps2_backend::json_boolean(prepared.at("ir_hit"));
            replay.session.runtime["session_mode"] = warm ? "Quick probe" : "Full replay";
            if (warm)
            {
                plan = *warm_plan;
            }
            else
            {
                plan.automatic_pending = false;
            }
            if (ps2_backend::plan_native_replay(replay, arguments.session) != plan)
            {
                throw std::runtime_error("Automatic mode plan changed during preparation");
            }
            if (stream_output)
            {
                std::cout << "Native backend: Automatic selected " << replay.session.runtime.at("session_mode")
                    << (warm ? " (authenticated existing IR)" : " (new IR)") << std::endl;
            }
        }
        const auto budget = plan.matched ? 0u :
            plan.quick_probe ? std::min(requested_budget, plan.probe_miss_limit) : requested_budget;
        const auto session_root = std::filesystem::absolute(arguments.session).lexically_normal();
        const auto metadata = path("metadata");
        const auto cache = path("cache");
        if (plan.matched)
        {
            auto results = ps2_backend::t_json::object();
            const auto selection = prepared.at("selection");
            const auto metadata_hash = ps2_backend::digest_regular_file(metadata).sha256;
            const auto pointer_hash = ps2_backend::digest_regular_file(cache / "native-active.json").sha256;
            for (const auto* arm : {"neutral", "cross"})
            {
                const bool cross = std::string_view(arm) == "cross";
                replay.session.runtime["pad_profile"] = cross ? "Cross replay" : "Neutral";
                const auto destination = cross ? session_root / "cross" : session_root;
                if (stream_output)
                {
                    std::cout << "Native backend: Known-cache CPU-only " << arm << " replay" << std::endl;
                }
                const auto result = ps2_backend::run_active_generation(plan.elf, metadata, arguments.recompiler,
                    arguments.source, arguments.tools, arguments.compiler, emitter, cache, profile, runner, hash,
                    destination, plan.max_dispatches, plan.timeout_ms, 0, workers, false,
                    {}, false, {}, false, false, {}, false, {}, replay, stream_output, selection);
                const auto code = ps2_backend::json_unsigned(result.at("exit_code"));
                const auto& report = result.at("report");
                if (ps2_backend::json_boolean(result.at("timed_out")) || (code != 0 && code != 3 && code != 4) ||
                    report.is_null() || ps2_backend::json_unsigned(report.at("dispatches")) != plan.max_dispatches ||
                    !result.at("publication").is_null() || result.at("selection") != selection ||
                    ps2_backend::digest_regular_file(metadata).sha256 != metadata_hash ||
                    ps2_backend::digest_regular_file(cache / "native-active.json").sha256 != pointer_hash)
                {
                    throw std::runtime_error(std::string("incomplete or changed matched replay: ") + arm);
                }
                results[arm] = ps2_backend::t_json{{"directory", cross ? "cross" : "."},
                    {"receipt_sha256", ps2_backend::digest_regular_file(destination / "session.json").sha256},
                    {"exit_code", code}, {"dispatches", report.at("dispatches")},
                    {"final_pc", report.at("final_pc")}, {"report_sha256", report.at("sha256")}};
            }
            const ps2_backend::t_json comparison{{"schema", "ps2-native-matched-replays-v1"},
                {"guest_cache_rebuilt_during_replays", false}, {"selection", selection},
                {"profile", profile}, {"max_dispatches", plan.max_dispatches},
                {"metadata_sha256", metadata_hash}, {"active_pointer_sha256", pointer_hash},
                {"results", results}};
            const auto pending = session_root / "comparison.json.tmp";
            const auto final = session_root / "comparison.json";
            if (std::filesystem::exists(final) || std::filesystem::is_symlink(std::filesystem::symlink_status(final)) ||
                std::filesystem::exists(pending) || std::filesystem::is_symlink(std::filesystem::symlink_status(pending)))
            {
                throw std::runtime_error("matched comparison already exists");
            }
            std::ofstream output(pending, std::ios::binary);
            output << comparison.dump(2) << '\n';
            output.close();
            if (!output)
            {
                throw std::runtime_error("matched comparison write failed");
            }
            std::filesystem::rename(pending, final);
            if (stream_output)
            {
                std::cout << "Native backend: Matched neutral/Cross complete" << std::endl;
            }
            else
            {
                std::cout << ps2_backend::t_json{{"preparation", prepared}, {"comparison", comparison}}.dump() << '\n';
            }
            return std::cout ? 0 : 1;
        }
        const unsigned pass_limit = plan.quick_probe ? plan.probe_passes : 1u;
        std::optional<ps2_backend::t_json> expected_selection;
        if (plan.quick_probe || automatic)
        {
            expected_selection = prepared.at("selection");
        }
        auto passes = ps2_backend::t_json::array();
        ps2_backend::t_json result;
        bool exhausted = false;
        for (unsigned pass = 1; pass <= pass_limit; ++pass)
        {
            const auto name = pass == 1 ? "." : "pass-" + std::to_string(pass);
            const auto destination = pass == 1 ? session_root : session_root / name;
            // Revalidate the same typed request, changing only the
            // session-local report path. Each guest pass starts afresh.
            if (stream_output && plan.quick_probe)
            {
                std::cout << "Native backend: Quick probe pass " << pass << '/' << pass_limit << std::endl;
            }
            result = ps2_backend::run_active_generation(plan.elf, metadata, arguments.recompiler,
                arguments.source, arguments.tools, arguments.compiler, emitter, cache, profile, runner, hash,
                destination, plan.max_dispatches, plan.timeout_ms, budget, workers, plan.quick_probe,
                patch ? std::optional<ps2_backend::s_data_patch_selection>(patch->primary) : std::nullopt,
                patch && patch->executable, patch ? patch->ram : std::nullopt,
                patch && patch->executable && patch->mode != "authenticated", patch && patch->overlay, bridge,
                patch && patch->live, {}, replay, stream_output, expected_selection, {},
                prepared.contains("deferred_pointer_sha256") ? &prepared : nullptr);
            if (!plan.quick_probe)
            {
                break;
            }
            const auto& publication = result.at("publication");
            const auto& report = result.at("report");
            const auto added = publication.is_null() ? 0u :
                ps2_backend::json_unsigned(publication.at("appended_functions"));
            // Match the reference retry predicate: a genuine miss,
            // cap reached, and a nonzero unresolved PC. Do not retry
            // on timeout, error, cancellation or arbitrary guest stops.
            exhausted = budget != 0 && added >= budget &&
                !ps2_backend::json_boolean(result.at("timed_out")) &&
                ps2_backend::json_unsigned(result.at("exit_code")) == 3u &&
                ps2_backend::json_boolean(result.at("expansion_budget_reached")) &&
                !report.is_null() && ps2_backend::json_unsigned(report.at("exit_reason")) == 3u &&
                ps2_backend::json_unsigned(report.at("dispatch_status")) == 0u &&
                ps2_backend::json_unsigned(report.at("final_pc")) != 0u;
            passes.push_back(ps2_backend::t_json{{"directory", name},
                {"receipt_sha256", ps2_backend::digest_regular_file(destination / "session.json").sha256},
                {"appended_functions", added}, {"retry_eligible", exhausted},
                {"exit_code", result.at("exit_code")}});
            if (!exhausted || pass == pass_limit)
            {
                break;
            }
            expected_selection = publication.at("selection");
        }
        if (plan.quick_probe)
        {
            const ps2_backend::t_json summary{{"schema", "ps2-native-quick-probe-v1"},
                {"pass_limit", pass_limit}, {"miss_budget_per_pass", budget},
                {"passes", passes}, {"budget_exhausted", exhausted},
                {"final_directory", passes.back().at("directory")},
                {"exit_code", result.at("exit_code")}, {"timed_out", result.at("timed_out")}};
            const auto pending = session_root / "probe-summary.json.tmp";
            const auto final = session_root / "probe-summary.json";
            if (std::filesystem::exists(final) || std::filesystem::is_symlink(std::filesystem::symlink_status(final)) ||
                std::filesystem::exists(pending) || std::filesystem::is_symlink(std::filesystem::symlink_status(pending)))
            {
                throw std::runtime_error("Quick probe summary already exists");
            }
            std::ofstream output(pending, std::ios::binary);
            output << summary.dump(2) << '\n';
            output.close();
            if (!output)
            {
                throw std::runtime_error("Quick probe summary write failed");
            }
            std::filesystem::rename(pending, final);
            if (stream_output && exhausted)
            {
                std::cout << "Native backend: Quick probe expansion pass limit reached" << std::endl;
            }
        }
        ps2_backend::t_json iop_bootstrap = nullptr;
        if (!plan.iop_build_out.empty())
        {
            const auto code = ps2_backend::json_unsigned(result.at("exit_code"));
            const auto& report = result.at("report");
            iop_bootstrap = ps2_backend::t_json{{"schema", "ps2-native-iop-bootstrap-v1"},
                {"exit_code", code}, {"build", nullptr}, {"status", "skipped"},
                {"error", ""}};
            if (!ps2_backend::json_boolean(result.at("timed_out")) &&
                (code == 0 || code == 3 || code == 4) && !report.is_null())
            {
                try
                {
                    if (ps2_backend::digest_regular_file(iop_lifter).sha256 != iop_lifter_hash)
                    {
                        throw std::runtime_error("IOP recompiler changed during guest replay");
                    }
                    if (ps2_backend::plan_native_replay(replay, session_root) != plan)
                    {
                        throw std::runtime_error("IOP bootstrap plan changed during guest replay");
                    }
                    const auto& capture = plan.environment.at("PS2_IOP_AOT_CAPTURE");
                    const auto capture_path = ps2_backend::backend_detail::path_from_utf8(capture);
                    if (stream_output)
                    {
                        std::cout << "Native backend: Building captured IOP modules after guest exit" << std::endl;
                    }
                    iop_bootstrap["build"] = ps2_backend::build_native_iop(capture_path,
                        iop_lifter, arguments.compiler, plan.iop_build_out, stream_output);
                    iop_bootstrap["status"] = "published";
                }
                catch (const std::exception& error)
                {
                    // Match the legacy bootstrap policy: preserve the
                    // stopped guest result; retain captures for retry.
                    iop_bootstrap["status"] = "failed";
                    iop_bootstrap["error"] = error.what();
                    std::cerr << "Native backend: IOP bootstrap failed; captures retained: "
                        << error.what() << '\n';
                }
            }
            const auto final = session_root / "iop-bootstrap.json";
            const auto pending = session_root / "iop-bootstrap.json.tmp";
            if (std::filesystem::exists(final) || std::filesystem::is_symlink(std::filesystem::symlink_status(final)) ||
                std::filesystem::exists(pending) || std::filesystem::is_symlink(std::filesystem::symlink_status(pending)))
            {
                throw std::runtime_error("IOP bootstrap evidence already exists");
            }
            std::ofstream output(pending, std::ios::binary);
            output << iop_bootstrap.dump(2) << '\n';
            output.close();
            if (!output)
            {
                throw std::runtime_error("IOP bootstrap evidence write failed");
            }
            std::filesystem::rename(pending, final);
        }
        if (stream_output)
        {
            // Machine-readable session receipt remains on disk.
            const auto code = ps2_backend::json_unsigned(result.at("exit_code"));
            const bool timed_out = ps2_backend::json_boolean(result.at("timed_out"));
            std::cout << "Native launcher: supervisor exited " << code
                << (timed_out ? " (timeout)" : "") << std::endl;
            return timed_out || code > 255u || !std::cout ? 1 : static_cast<int>(code);
        }
        auto response = ps2_backend::t_json{{"preparation", prepared}, {"session", result}};
        if (!iop_bootstrap.is_null())
        {
            response["iop_bootstrap"] = iop_bootstrap;
        }
        if (automatic)
        {
            response["automatic_selection"] = replay.session.runtime.at("session_mode");
        }
        std::cout << response.dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int run_active(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        const auto hash = std::filesystem::path(argv[11]).u8string();
        std::cout << ps2_backend::run_active_generation(argv[2], argv[3], argv[4],
            argv[5], argv[6], argv[7], std::filesystem::canonical(argv[0]),
            argv[8], parse_number(argv[9], e_numeric_limit::profile), argv[10],
            std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()),
            argv[12], parse_number(argv[13], e_numeric_limit::max_dispatches),
            parse_number(argv[14], e_numeric_limit::timeout_ms), argc == 17 ? parse_number(argv[15], e_numeric_limit::miss_budget) : 0,
            argc == 17 ? parse_number(argv[16], e_numeric_limit::workers) : 1, command == "run-active-live-persist").dump() << '\n';
        return std::cout ? 0 : 1;
    }

    int run_active_patch(const std::filesystem::path& command, int argc, t_cli_char** argv)
    {
        ps2_backend::s_data_patch_selection patch{argv[15], argument_text(argv[16]), {}};
        std::optional<ps2_backend::s_data_patch_selection> combined;
        std::optional<ps2_backend::s_orc_bridge> bridge;
        const bool combined_command = command == "run-active-combined" ||
            command == "run-active-combined-sparse" || command == "run-active-combined-jit" ||
            command == "run-active-combined-jit-discover" || command == "run-active-combined-jit-groups";
        const bool live_groups = command == "run-active-jit-groups" || command == "run-active-combined-jit-groups";
        std::vector<std::uint32_t> diagnostic_masks;
        const bool discover = command == "run-active-jit-discover" || command == "run-active-combined-jit-discover";
        const bool jit_command = command == "run-active-jit" || command == "run-active-combined-jit" || discover || live_groups;
        unsigned miss_budget = 0;
        int first_group = 17;
        if (jit_command)
        {
            if (argc < 20)
            {
                throw std::runtime_error("JIT requires bridge, bridge digest and explicit groups");
            }
            bridge = ps2_backend::s_orc_bridge{argv[17], argument_text(argv[18])};
            first_group = 19;
            if (discover)
            {
                if (argc < 21)
                {
                    throw std::runtime_error("ordinary discovery requires a miss budget and groups");
                }
                miss_budget = parse_number(argv[19], e_numeric_limit::miss_budget);
                if (miss_budget == 0)
                {
                    throw std::runtime_error("ordinary discovery budget must be positive");
                }
                first_group = 20;
            }
        }
        if (live_groups)
        {
            // Optional deterministic diagnostic schedule, before
            // group names. Normal live clients write request files.
            while (first_group < argc && argument_text(argv[first_group]).starts_with("--live-mask="))
            {
                const auto mask = argument_text(argv[first_group]).substr(12);
                diagnostic_masks.push_back(parse_number(mask.c_str(), e_numeric_limit::live_mask));
                ++first_group;
            }
        }
        for (int index = first_group; index < argc; ++index)
        {
            const auto group = argument_text(argv[index]);
            if (combined_command && group == "--")
            {
                if (combined || patch.groups.empty())
                {
                    throw std::runtime_error("invalid combined patch group separator");
                }
                combined = ps2_backend::s_data_patch_selection{patch.directory, patch.sha256, {}};
            }
            else if (combined)
            {
                combined->groups.push_back(group);
            }
            else
            {
                patch.groups.push_back(group);
            }
        }
        if (combined_command && (!combined || combined->groups.empty()))
        {
            throw std::runtime_error("combined patch requires explicit executable and RAM groups");
        }
        std::cout << ps2_backend::run_active_generation(argv[2], argv[3], argv[4],
            argv[5], argv[6], argv[7], std::filesystem::canonical(argv[0]),
            argv[8], parse_number(argv[9], e_numeric_limit::profile), argv[10], argument_text(argv[11]),
            argv[12], parse_number(argv[13], e_numeric_limit::max_dispatches),
            parse_number(argv[14], e_numeric_limit::timeout_ms), miss_budget, 1, false, patch, command != "run-active-data", combined,
            command == "run-active-code-sparse" || command == "run-active-overlay" || jit_command ||
            command == "run-active-combined-sparse",
            command == "run-active-overlay", bridge, live_groups, diagnostic_masks).dump() << '\n';
        return std::cout ? 0 : 1;
    }
}
