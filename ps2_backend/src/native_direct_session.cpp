#include "native_activation_detail.h"
#include "ps2_backend/direct.h"
#include "ps2_backend/iop_catalogue.h"
#include "ps2_backend/sha256.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace ps2_backend
{
    namespace
    {
        using native_activation_detail::require;
        using native_activation_detail::utf8;
        using native_activation_detail::from_utf8;
    }

    t_json run_direct_preparation(const s_direct_preparation_request& request,
        const std::filesystem::path& recompiler, const std::filesystem::path& source,
        const std::filesystem::path& tools, const std::filesystem::path& compiler,
        const std::filesystem::path& emitter, const std::filesystem::path& runner,
        std::string_view runner_sha256, const std::filesystem::path& session,
        bool stream_output)
    {
        const bool boot = request.phase == e_direct_phase::boot_expansion;
        require(request.phase != e_direct_phase::boot_final, "Direct Boot requires its expansion phase");
        const auto dest = std::filesystem::absolute(session).lexically_normal();
        require(std::filesystem::is_directory(dest.parent_path()) &&
            std::filesystem::canonical(dest.parent_path()) == dest.parent_path() &&
            !std::filesystem::exists(dest) && !std::filesystem::is_symlink(std::filesystem::symlink_status(dest)),
            "Direct session must be fresh");
        const auto plan = plan_direct_preparation_session(request, dest);
        const auto path = [&](const char* key) { return from_utf8(json_text(plan.at(key))); };
        const auto number = [&](const char* key) { return static_cast<unsigned>(json_unsigned(plan.at(key))); };
        const auto root = std::filesystem::canonical(request.workspace);
        const auto [selected_recompiler, selected_runner] = direct_build_tools(plan);
        require(std::filesystem::canonical(recompiler) == selected_recompiler &&
            std::filesystem::canonical(runner) == selected_runner,
            "Direct build directory or configuration differs from supplied tools");
        require(valid_sha256(runner_sha256) && digest_regular_file(runner).sha256 == runner_sha256,
            "Direct game runner digest differs");
        const auto profile = number("profile");
        const auto workers = number("workers");
        const auto timeout = number("timeout_ms");
        const auto reuse = json_boolean(plan.at("no_recompile"));
        const auto relink = json_boolean(plan.at("relink_existing"));
        const auto prepared = prepare_disc_generation(root, path("disc"), recompiler,
            source, tools, compiler, emitter, profile, workers, timeout, stream_output,
            reuse || relink, false, relink, reuse);
        require(from_utf8(json_text(prepared.at("elf"))) == path("elf") &&
            plan_direct_preparation_session(request, dest) == plan,
            "Direct game plan changed during preparation");
        if (json_boolean(plan.at("link_only")))
        {
            require(std::filesystem::create_directory(dest), "Direct link-only session appeared");
            const t_json receipt{{"schema", "ps2-native-direct-link-only-v1"},
                {"plan", plan}, {"preparation", prepared}, {"exit_code", 0u}, {"timed_out", false}};
            std::ofstream output(dest / "link-only.json", std::ios::binary);
            output << receipt.dump(2) << '\n';
            output.close();
            require(static_cast<bool>(output), "Direct link-only receipt write failed");
            return receipt;
        }
        auto selection = prepared.at("selection");
        const auto execute = [&](const s_direct_preparation_request& phase,
                                 const std::filesystem::path& folder)
        {
            const auto current = plan_direct_preparation_session(phase, folder);
            for (const char* key : {"elf", "disc", "work", "build", "configuration", "profile",
                                    "workers", "timeout_ms", "outputs", "input_hashes",
                                    "iop_catalogue", "iop_catalogue_error",
                                    "diagnostic_targets", "diagnostic_previous"})
            {
                require(current.at(key) == plan.at(key), "Direct preparation input changed between phases");
            }
            const auto budget = static_cast<unsigned>(json_unsigned(current.at("miss_budget")));
            const auto dispatches = static_cast<std::uint32_t>(json_unsigned(current.at("max_dispatches")));
            return run_active_generation(path("elf"), from_utf8(json_text(prepared.at("metadata"))),
                recompiler, source, tools, compiler, emitter, from_utf8(json_text(prepared.at("cache"))),
                profile, runner, runner_sha256, folder, dispatches, timeout, budget, workers,
                budget != 0, {}, false, {}, false, false, {}, false, {}, {}, stream_output,
                selection, phase);
        };
        if (!boot)
        {
            const auto result = execute(request, dest);
            return t_json{{"schema", "ps2-native-direct-game-v1"}, {"preparation", prepared},
                {"session", result}, {"exit_code", result.at("exit_code")}, {"timed_out", result.at("timed_out")}};
        }
        require(std::filesystem::create_directory(dest), "Direct Boot session appeared");
        auto catalogue = plan.at("iop_catalogue");
        auto catalogue_error = json_text(plan.at("iop_catalogue_error"));
        const auto catalogue_path = dest / (json_boolean(plan.at("quick_probe")) ?
            "quick-probe-iop-disc-catalog.json" : "iop-disc-catalog.json");
        const auto write_catalogue = [&](const t_json& value)
        {
            // The Boot session is fresh and private; publication uses a
            // temporary file and preserves static evidence separately.
            const auto target = catalogue_path;
            require(!std::filesystem::exists(target) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(target)),
                "Direct IOP catalogue destination appeared");
            const auto temporary = dest / ".iop-catalogue.tmp";
            require(!std::filesystem::exists(temporary) &&
                !std::filesystem::is_symlink(std::filesystem::symlink_status(temporary)),
                "Direct IOP catalogue staging appeared");
            std::ofstream output(temporary, std::ios::binary);
            output << value.dump(2) << '\n';
            output.close();
            require(static_cast<bool>(output), "Direct IOP catalogue write failed");
            std::filesystem::rename(temporary, target);
        };
        if (!catalogue.is_null())
        {
            // Retain the pre-execution evidence even if the runner fails.
            const auto initial = dest / "iop-static-catalog.json";
            std::ofstream output(initial, std::ios::binary);
            output << catalogue.dump(2) << '\n';
            output.close();
            require(static_cast<bool>(output), "Direct static IOP catalogue write failed");
            if (stream_output)
            {
                std::cout << "IOP disc discovery: " << catalogue.at("resolved_count") << '/'
                    << catalogue.at("candidates").size() << " candidates resolved; no modules started" << std::endl;
            }
        }
        else if (stream_output && !catalogue_error.empty())
        {
            std::cout << "IOP disc discovery unavailable: " << catalogue_error << std::endl;
        }
        const auto limit = number("expansion_passes");
        const auto budget = number("miss_budget");
        const bool quick = json_boolean(plan.at("quick_probe"));
        const auto valid_stop = [](const t_json& result)
        {
            const auto code = json_unsigned(result.at("exit_code"));
            return !json_boolean(result.at("timed_out")) && (code == 0 || code == 3 || code == 4) &&
                !result.at("report").is_null();
        };
        auto passes = t_json::array();
        t_json result;
        std::filesystem::path last;
        bool exhausted = false;
        for (unsigned pass = 1; pass <= limit; ++pass)
        {
            const auto name = "expansion-" + std::to_string(pass);
            last = dest / name;
            if (stream_output)
            {
                std::cout << "=== Expansion pass " << pass << '/' << limit
                          << " (up to " << budget << " new functions) ===" << std::endl;
            }
            result = execute(request, last);
            const auto& publication = result.at("publication");
            const auto& report = result.at("report");
            const auto added = publication.is_null() ? 0u : json_unsigned(publication.at("appended_functions"));
            exhausted = valid_stop(result) && added >= budget &&
                json_unsigned(result.at("exit_code")) == 3u &&
                json_boolean(result.at("expansion_budget_reached")) &&
                json_unsigned(report.at("exit_reason")) == 3u &&
                json_unsigned(report.at("dispatch_status")) == 0u &&
                json_unsigned(report.at("final_pc")) != 0u;
            passes.push_back(t_json{{"directory", name},
                {"receipt_sha256", digest_regular_file(last / "session.json").sha256},
                {"appended_functions", added}, {"retry_eligible", exhausted},
                {"exit_code", result.at("exit_code")}});
            if (!publication.is_null())
            {
                selection = publication.at("selection");
            }
            if (!exhausted || pass == limit)
            {
                break;
            }
        }
        auto published = t_json::object();
        t_json final = nullptr;
        if (valid_stop(result))
        {
            if (quick)
            {
                const auto current = plan_direct_preparation_session(request, last);
                require(current == result.at("direct_plan"), "Direct Quick probe publication plan changed");
                published = publish_direct_preparation_outputs(current, last);
            }
            else
            {
                auto replay = request;
                replay.phase = e_direct_phase::boot_final;
                last = dest / "final";
                if (stream_output)
                {
                    std::cout << "=== Final traced replay: " << utf8(last / "runner.log")
                              << " ===" << std::endl;
                }
                result = execute(replay, last);
                final = t_json{{"directory", "final"},
                    {"receipt_sha256", digest_regular_file(last / "session.json").sha256},
                    {"exit_code", result.at("exit_code")}};
                published = result.at("published_outputs");
            }
        }
        t_json catalogue_receipt = nullptr;
        if (!catalogue.is_null())
        {
            // Quick probe and failed expansion retain only static evidence.
            // A valid final stopped report binds the sole runtime log.
            if (!quick && !final.is_null() && valid_stop(result))
            {
                try
                {
                    catalogue = reconcile_iop_loadfile(catalogue, last / "runner.log",
                        json_text(result.at("log_sha256")));
                }
                catch (const std::exception& error)
                {
                    catalogue_error = error.what();
                    if (stream_output)
                    {
                        std::cout << "IOP committed LOADFILE evidence unavailable: "
                            << catalogue_error << std::endl;
                    }
                }
            }
            write_catalogue(catalogue);
            catalogue_receipt = t_json{{"file", utf8(catalogue_path.filename())},
                {"sha256", digest_regular_file(catalogue_path).sha256},
                {"runtime_evidence_source", catalogue.at("runtime_evidence_source")}};
        }
        const t_json summary{{"schema", "ps2-native-direct-boot-v1"}, {"preparation", prepared},
            {"iop_catalogue", catalogue_receipt}, {"iop_catalogue_error", catalogue_error},
            {"quick_probe", quick}, {"expansion_passes", passes}, {"budget_exhausted", exhausted},
            {"final_replay", final}, {"published_outputs", published},
            {"exit_code", result.at("exit_code")}, {"timed_out", result.at("timed_out")}};
        const auto pending = dest / "boot-summary.json.tmp";
        std::ofstream output(pending, std::ios::binary);
        output << summary.dump(2) << '\n';
        output.close();
        require(static_cast<bool>(output), "Direct Boot summary write failed");
        std::filesystem::rename(pending, dest / "boot-summary.json");
        return summary;
    }
}
