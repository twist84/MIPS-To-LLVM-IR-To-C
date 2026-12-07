#include "ps2_backend/native_emit.h"
#include "ps2_backend/file_lock.h"
#include "ps2_backend/live_miss.h"
#include "ps2_backend/append_publication.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/native_iop.h"
#include "ps2_backend/native_vu1.h"

#include <exception>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    template <typename Char>
    unsigned parse_number(const Char* raw, unsigned maximum)
    {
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

    template <typename Char>
    int run(int argc, Char** argv)
    {
        try
        {
            const auto command = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
            if (command == "probe-ntfs" && argc == 3)
            {
                // Read-only diagnostic, independent of any persistent
                // proof, generation activation or guest execution.
                const auto started = std::chrono::steady_clock::now();
                const auto baseline = ps2_backend::digest_regular_file(argv[2]);
                const auto hashed = std::chrono::steady_clock::now();
                const auto cold = ps2_backend::verify_incremental_file(argv[2], baseline.sha256);
                const auto checkpointed = std::chrono::steady_clock::now();
                const auto warm = ps2_backend::verify_incremental_file(argv[2], baseline.sha256, cold.stamp);
                const auto finished = std::chrono::steady_clock::now();
                const auto ms = [](auto duration)
                {
                    return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
                };
                const auto observation = [](const ps2_backend::s_ntfs_observation& detail)
                {
                    return ps2_backend::t_json{{"status", detail.status},
                        {"win32_error", detail.win32_error}, {"record_version", detail.record_version},
                        {"volume_method", detail.volume_method}, {"volume_attempts", detail.volume_attempts}};
                };
                std::cout << ps2_backend::t_json{
                    {"schema", "ps2-ntfs-probe-v1"}, {"size", baseline.size},
                    {"sha256", baseline.sha256}, {"checkpoint_available", cold.stamp.has_value()},
                    {"warm_reused", warm.reused}, {"full_hash_ms", ms(hashed - started)},
                    {"checkpoint_ms", ms(checkpointed - hashed)}, {"warm_check_ms", ms(finished - checkpointed)},
                    {"cold_before", observation(cold.before)}, {"cold_after", observation(cold.after)},
                    {"warm_before", observation(warm.before)}, {"warm_after", observation(warm.after)}
                }.dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "probe-ntfs-inventory" && (argc == 3 || argc == 4))
            {
                // Compare the same flat inventory using the actual bounded
                // parallel verifier. Never load or publish a proof, nor
                // make a generation admission decision from these hashes.
                const auto minimum_checkpoint_bytes = argc == 4 ?
                    parse_number(argv[3], 1024u * 1024u * 1024u) : 0u;
                const auto root = std::filesystem::absolute(argv[2]).lexically_normal();
                std::vector<std::filesystem::path> paths;
                for (const auto& entry : std::filesystem::directory_iterator(root))
                {
                    const auto ext = entry.path().extension();
                    if (ext == ".ll" || ext == ".obj" || ext == ".o")
                    {
                        paths.push_back(entry.path());
                    }
                }
                if (paths.empty())
                {
                    throw std::runtime_error("no IR or object files in diagnostic directory");
                }
                std::sort(paths.begin(), paths.end());
                const auto started = std::chrono::steady_clock::now();
                const auto baseline = ps2_backend::digest_regular_files(paths);
                const auto hashed = std::chrono::steady_clock::now();
                std::vector<ps2_backend::s_expected_file> expected;
                expected.reserve(paths.size());
                std::uint64_t bytes{}, candidate_bytes{};
                std::size_t candidate_files{};
                for (std::size_t i = 0; i < paths.size(); ++i)
                {
                    expected.push_back({paths[i], baseline[i].sha256});
                    bytes += baseline[i].size;
                    if (baseline[i].size >= minimum_checkpoint_bytes)
                    {
                        candidate_bytes += baseline[i].size;
                        ++candidate_files;
                    }
                }
                ps2_backend::c_incremental_inventory inventory({}, std::string(64, '0'));
                const auto cold_started = std::chrono::steady_clock::now();
                const auto cold = inventory.verify(expected, minimum_checkpoint_bytes);
                const auto checkpointed = std::chrono::steady_clock::now();
                const auto warm = inventory.verify(expected, minimum_checkpoint_bytes);
                const auto finished = std::chrono::steady_clock::now();
                if (inventory.publish())
                {
                    throw std::runtime_error("diagnostic inventory must not publish");
                }
                for (std::size_t i = 0; i < baseline.size(); ++i)
                {
                    if (cold.digests[i].sha256 != baseline[i].sha256 ||
                        warm.digests[i].sha256 != baseline[i].sha256 ||
                        cold.digests[i].size != baseline[i].size ||
                        warm.digests[i].size != baseline[i].size)
                    {
                        throw std::runtime_error("diagnostic inventory digest differs");
                    }
                }
                const auto ms = [](auto duration)
                {
                    return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
                };
                const auto counts = [](const ps2_backend::s_inventory_verification& result)
                {
                    return ps2_backend::t_json{{"reused", result.reused},
                        {"hashed", result.hashed}, {"checkpointed", result.checkpointed}};
                };
                std::cout << ps2_backend::t_json{
                    {"schema", "ps2-ntfs-inventory-probe-v1"}, {"files", paths.size()},
                    {"bytes", bytes}, {"minimum_checkpoint_bytes", minimum_checkpoint_bytes},
                    {"candidate_files", candidate_files}, {"candidate_bytes", candidate_bytes},
                    {"full_hash_ms", ms(hashed - started)},
                    {"checkpoint_ms", ms(checkpointed - cold_started)},
                    {"warm_check_ms", ms(finished - checkpointed)},
                    {"cold", counts(cold)}, {"warm", counts(warm)}
                }.dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "build-vu1-static" && argc == 6)
            {
                std::cout << ps2_backend::build_native_vu1_static(argv[2], argv[3], argv[4], argv[5]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "build-iop-aot" && argc == 6)
            {
                std::cout << ps2_backend::build_native_iop(argv[2], argv[3], argv[4], argv[5]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "native-target" && argc == 2)
            {
                std::cout << ps2_backend::native_target_identity().dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "verify-ir" && argc == 3)
            {
                std::cout << ps2_backend::verify_native_ir(argv[2]).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "emit-one" && argc == 5)
            {
                const std::filesystem::path profile(argv[4]);
                const auto text = profile.native();
                if (text.size() != 1 || text.front() < '0' || text.front() > '5')
                {
                    throw std::runtime_error("emit profile must be 0-5");
                }
                std::cout << ps2_backend::emit_native_module(argv[2], argv[3],
                    static_cast<unsigned>(text.front() - '0')).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "emit-batch" && (argc == 6 || argc == 8))
            {
                std::optional<ps2_backend::s_previous_batch> previous;
                if (argc == 8)
                {
                    const auto hash = std::filesystem::path(argv[7]).u8string();
                    previous = ps2_backend::s_previous_batch{argv[6],
                        std::string(reinterpret_cast<const char*>(hash.data()), hash.size())};
                }
                std::cout << ps2_backend::emit_native_batch(argv[2], argv[3],
                    std::filesystem::canonical(argv[0]), parse_number(argv[4], 5),
                    parse_number(argv[5], 64), previous).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "link-batch" && (argc == 8 || argc == 10))
            {
                const auto hash = std::filesystem::path(argv[4]).u8string();
                std::optional<ps2_backend::s_previous_batch> previous;
                if (argc == 10)
                {
                    const auto old_hash = std::filesystem::path(argv[9]).u8string();
                    previous = ps2_backend::s_previous_batch{argv[8],
                        std::string(reinterpret_cast<const char*>(old_hash.data()), old_hash.size())};
                }
                std::cout << ps2_backend::execute_data_link(argv[2], argv[3],
                    std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()),
                    argv[5], argv[6], argv[7], previous).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if ((command == "run-direct-game" || command == "run-direct-game-stream" ||
                 command == "run-direct-boot" || command == "run-direct-boot-stream") && argc >= 11)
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
            if ((command == "run-disc-config" || command == "run-disc-config-stream") && argc == 14)
            {
                // Resolve the exact single/multi-config tools and pin the
                // runner digest. Dispatch the same typed replay entry point
                // in-process; no shell, Python or second supervisor.
                const auto workspace = std::filesystem::canonical(argv[2]);
                const auto [recompiler, runner] = ps2_backend::direct_build_tools(
                    build_selection(workspace, argv[4], argv[5]));
                const auto runner_hash = ps2_backend::digest_regular_file(runner).sha256;
                const std::vector<std::filesystem::path> arguments{
                    argv[0], command == "run-disc-config-stream" ?
                        "run-disc-session-stream" : "run-disc-session",
                    workspace, argv[3], recompiler, argv[6], argv[7], argv[8],
                    argv[11], argv[12], runner, runner_hash, argv[9], argv[10], argv[13]};
                std::vector<std::basic_string<Char>> values;
                values.reserve(arguments.size());
                for (const auto& argument : arguments)
                {
                    values.push_back(argument.native());
                }
                std::vector<Char*> pointers;
                pointers.reserve(values.size() + 1);
                for (auto& value : values)
                {
                    pointers.push_back(value.data());
                }
                pointers.push_back(nullptr);
                return run(static_cast<int>(values.size()), pointers.data());
            }
            if ((command == "run-disc-session" || command == "run-disc-session-stream") && argc == 15)
            {
                const bool stream_output = command == "run-disc-session-stream";
                auto replay = ps2_backend::read_native_replay_request(argv[2], argv[3],
                    ps2_backend::read_manifest(argv[13]));
                auto plan = ps2_backend::plan_native_replay(replay, argv[12]);
                const bool automatic = plan.automatic_pending;
                std::optional<ps2_backend::s_native_replay_plan> warm_plan;
                if (automatic)
                {
                    auto warm = replay;
                    warm.session.runtime["session_mode"] = "Quick probe";
                    warm_plan = ps2_backend::plan_native_replay(warm, argv[12]);
                }
                const auto profile = std::filesystem::path(argv[8]) == "auto" ?
                    (replay.p40 ? 5u : 0u) : parse_number(argv[8], 5);
                if (replay.p40 && profile != 5)
                {
                    throw std::runtime_error("native P40 requires SDK profile 5");
                }
                const auto workers = parse_number(argv[9], 64);
                const auto requested_budget = parse_number(argv[14], 128);
                if (plan.matched)
                {
                    // Both profiles are fixed by the paired experiment,
                    // regardless of the saved single-session pad settings.
                    replay.session.runtime["pad_profile"] = "Neutral";
                    plan = ps2_backend::plan_native_replay(replay, argv[12]);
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
                const auto emitter = std::filesystem::canonical(argv[0]);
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
                        std::filesystem::canonical(argv[4]).parent_path() / iop_name);
                    iop_lifter_hash = ps2_backend::digest_regular_file(iop_lifter).sha256;
                }
                if (plan.recover)
                {
                    const auto dest = std::filesystem::absolute(argv[12]).lexically_normal();
                    if (!std::filesystem::is_directory(dest.parent_path()) ||
                        std::filesystem::canonical(dest.parent_path()) != dest.parent_path() ||
                        std::filesystem::exists(dest) ||
                        std::filesystem::is_symlink(std::filesystem::symlink_status(dest)))
                    {
                        throw std::runtime_error("recovery evidence directory must be fresh");
                    }
                    const auto prepared = ps2_backend::prepare_disc_generation(argv[2], plan.disc, argv[4],
                        argv[5], argv[6], argv[7], emitter, profile, workers, plan.timeout_ms,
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
                const auto runner = std::filesystem::absolute(argv[10]).lexically_normal();
                const auto raw_hash = std::filesystem::path(argv[11]).u8string();
                const std::string hash(reinterpret_cast<const char*>(raw_hash.data()), raw_hash.size());
                if (!ps2_backend::valid_sha256(hash) ||
                    ps2_backend::digest_regular_file(runner).sha256 != hash)
                {
                    throw std::runtime_error("native replay runner digest differs");
                }
                auto prepared = ps2_backend::prepare_disc_generation(argv[2], plan.disc, argv[4],
                    argv[5], argv[6], argv[7], emitter, profile, workers, plan.timeout_ms, stream_output,
                    plan.matched, false, false, false, !automatic && !plan.matched && !plan.quick_probe);
                const auto path = [&](const char* key)
                {
                    const auto& value = ps2_backend::json_text(prepared.at(key));
                    return std::filesystem::path(std::u8string(
                        reinterpret_cast<const char8_t*>(value.data()), value.size()));
                };
                if (path("elf") != plan.elf || ps2_backend::plan_native_replay(replay, argv[12]) != plan)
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
                    if (ps2_backend::plan_native_replay(replay, argv[12]) != plan)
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
                const auto session_root = std::filesystem::absolute(argv[12]).lexically_normal();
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
                        const auto result = ps2_backend::run_active_generation(plan.elf, metadata, argv[4],
                            argv[5], argv[6], argv[7], emitter, cache, profile, runner, hash,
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
                    result = ps2_backend::run_active_generation(plan.elf, metadata, argv[4],
                        argv[5], argv[6], argv[7], emitter, cache, profile, runner, hash,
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
                            const auto capture_path = std::filesystem::path(std::u8string(
                                reinterpret_cast<const char8_t*>(capture.data()), capture.size()));
                            if (stream_output)
                            {
                                std::cout << "Native backend: Building captured IOP modules after guest exit" << std::endl;
                            }
                            iop_bootstrap["build"] = ps2_backend::build_native_iop(capture_path,
                                iop_lifter, argv[7], plan.iop_build_out, stream_output);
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
            if ((command == "prepare-disc" && (argc == 11 || argc == 12)) ||
                (command == "prepare-disc-config" && (argc == 12 || argc == 13)))
            {
                const bool configured = command == "prepare-disc-config";
                const int offset = configured ? 1 : 0;
                const auto mode = argc == 12 + offset ?
                    argument_text(argv[11 + offset]) : std::string("prepare");
                const bool existing = mode == "existing" || mode == "reuse" || mode == "relink";
                const bool recover = mode == "recover";
                if (mode != "prepare" && !existing && !recover)
                {
                    throw std::runtime_error("invalid maintenance preparation mode");
                }
                // The existing locked preparation engine owns every source,
                // profile, generation and recovery decision. Never defer
                // authentication in a standalone maintenance operation.
                const auto workspace = configured ? std::filesystem::canonical(argv[2]) :
                    std::filesystem::path(argv[2]);
                const auto recompiler = configured ? ps2_backend::direct_build_recompiler(
                    build_selection(workspace, argv[4], argv[5])) : std::filesystem::path(argv[4]);
                std::cout << ps2_backend::prepare_disc_generation(workspace, argv[3], recompiler,
                    argv[5 + offset], argv[6 + offset], argv[7 + offset],
                    std::filesystem::canonical(argv[0]),
                    parse_number(argv[8 + offset], 5), parse_number(argv[9 + offset], 64),
                    parse_number(argv[10 + offset], 86400000u), false, existing || recover, recover,
                    mode == "relink", mode == "reuse", false).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "prepare-generation" && argc == 11)
            {
                const ps2_backend::c_file_lock lock(ps2_backend::shared_ir_lock_path(argv[3]));
                std::cout << ps2_backend::prepare_native_generation(argv[2], argv[3], argv[4],
                    argv[5], argv[6], argv[7], std::filesystem::canonical(argv[0]),
                    argv[8], parse_number(argv[9], 5), parse_number(argv[10], 64)).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if ((command == "activate-generation" && argc == 12) ||
                (command == "check-active" && argc == 10))
            {
                std::optional<ps2_backend::s_previous_batch> candidate;
                if (argc == 12)
                {
                    const auto hash = std::filesystem::path(argv[11]).u8string();
                    candidate = ps2_backend::s_previous_batch{argv[10],
                        std::string(reinterpret_cast<const char*>(hash.data()), hash.size())};
                }
                std::cout << ps2_backend::select_native_generation(argv[2], argv[3], argv[4],
                    argv[5], argv[6], argv[7], std::filesystem::canonical(argv[0]),
                    argv[8], parse_number(argv[9], 5), candidate).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if ((command == "run-active" && argc == 15) ||
                ((command == "run-active-live" || command == "run-active-live-persist") && argc == 17))
            {
                const auto hash = std::filesystem::path(argv[11]).u8string();
                std::cout << ps2_backend::run_active_generation(argv[2], argv[3], argv[4],
                    argv[5], argv[6], argv[7], std::filesystem::canonical(argv[0]),
                    argv[8], parse_number(argv[9], 5), argv[10],
                    std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()),
                    argv[12], parse_number(argv[13], 1000000000u),
                    parse_number(argv[14], 86400000u), argc == 17 ? parse_number(argv[15], 128) : 0,
                    argc == 17 ? parse_number(argv[16], 64) : 1, command == "run-active-live-persist").dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if ((command == "run-active-data" || command == "run-active-code" || command == "run-active-combined" || command == "run-active-code-sparse" || command == "run-active-overlay" || command == "run-active-jit" ||
                 command == "run-active-combined-sparse" || command == "run-active-combined-jit" ||
                 command == "run-active-jit-discover" || command == "run-active-combined-jit-discover" ||
                 command == "run-active-jit-groups" || command == "run-active-combined-jit-groups") && argc >= 18)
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
                        miss_budget = parse_number(argv[19], 128);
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
                        diagnostic_masks.push_back(parse_number(mask.c_str(), 0xffffffffu));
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
                    argv[8], parse_number(argv[9], 5), argv[10], argument_text(argv[11]),
                    argv[12], parse_number(argv[13], 1000000000u),
                    parse_number(argv[14], 86400000u), miss_budget, 1, false, patch, command != "run-active-data", combined,
                    command == "run-active-code-sparse" || command == "run-active-overlay" || jit_command ||
                    command == "run-active-combined-sparse",
                    command == "run-active-overlay", bridge, live_groups, diagnostic_masks).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "reconstruct-ir-backup" && argc == 11)
            {
                std::cout << ps2_backend::reconstruct_ir_backup(argv[2], argv[3], argv[4],
                    argv[5], argv[6], argument_text(argv[7]), argument_text(argv[8]), argv[9],
                    parse_number(argv[10], 86400000u)).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "reconstruct-known-ir" && argc == 10)
            {
                const auto hash = std::filesystem::path(argv[7]).u8string();
                std::cout << ps2_backend::reconstruct_known_ir(argv[2], argv[3], argv[4], argv[5], argv[6],
                    std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()),
                    argv[8], parse_number(argv[9], 86400000u)).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "recover-append" && argc == 8)
            {
                const ps2_backend::c_file_lock lock(ps2_backend::shared_ir_lock_path(argv[3]));
                const auto hash = std::filesystem::path(argv[7]).u8string();
                std::cout << ps2_backend::recover_live_append(argv[2], argv[3], argv[4], argv[5], argv[6],
                    std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size())).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "stage-miss" && argc == 9)
            {
                const ps2_backend::c_file_lock lock(ps2_backend::shared_ir_lock_path(argv[3]));
                const auto raw = std::filesystem::path(argv[8]).u8string();
                auto value = std::string_view(reinterpret_cast<const char*>(raw.data()), raw.size());
                int base = 10;
                if (value.starts_with("0x") || value.starts_with("0X"))
                {
                    value.remove_prefix(2);
                    base = 16;
                }
                std::uint32_t pc{};
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), pc, base);
                if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
                {
                    throw std::runtime_error("invalid cache miss PC");
                }
                std::cout << ps2_backend::stage_live_miss(argv[2], argv[3], argv[4],
                    argv[5], argv[6], argv[7], pc).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            if (command == "link-miss" && argc == 14)
            {
                const auto hash = std::filesystem::path(argv[11]).u8string();
                std::cout << ps2_backend::link_staged_miss(argv[2], argv[3], argv[4], argv[5],
                    argv[6], argv[7], std::filesystem::canonical(argv[0]), argv[8],
                    parse_number(argv[9], 5), argv[10],
                    std::string_view(reinterpret_cast<const char*>(hash.data()), hash.size()),
                    argv[12], parse_number(argv[13], 64)).dump() << '\n';
                return std::cout ? 0 : 1;
            }
            std::cerr << "Usage: ps2_backend_llvm_cli native-target\n"
                "       ps2_backend_llvm_cli probe-ntfs FILE\n"
                "       ps2_backend_llvm_cli probe-ntfs-inventory DIRECTORY [MIN_CHECKPOINT_BYTES]\n"
                "       ps2_backend_llvm_cli build-vu1-static CAPTURE VU1_RECOMP COMPILER FRESH_STATIC_DIRECTORY\n"
                "       ps2_backend_llvm_cli build-iop-aot CAPTURE IOP_RECOMP COMPILER OUTPUT\n"
                "       ps2_backend_llvm_cli verify-ir INPUT.ll|DIRECTORY\n"
                "       ps2_backend_llvm_cli emit-one INPUT.ll FRESH_DIRECTORY PROFILE\n"
                "       ps2_backend_llvm_cli emit-batch INPUTS_JSON FRESH_DIRECTORY PROFILE WORKERS [PREVIOUS RECEIPT_SHA256]\n"
                "       ps2_backend_llvm_cli link-batch META BATCH RECEIPT_SHA256 SOURCE COMPILER FRESH_DIRECTORY [PREVIOUS LINK_RECEIPT_SHA256]\n"
                "       ps2_backend_llvm_cli run-disc-session WORKSPACE DISC RECOMP SOURCE TOOLS COMPILER PROFILE WORKERS RUNNER SHA256 SESSION SETTINGS_JSON MISS_BUDGET\n"
                "       ps2_backend_llvm_cli run-disc-session-stream (same arguments; live output and guest exit status)\n"
                "       ps2_backend_llvm_cli run-disc-config|run-disc-config-stream WORKSPACE DISC BUILD CONFIG SOURCE TOOLS COMPILER SESSION SETTINGS_JSON PROFILE WORKERS MISS_BUDGET\n"
                "       ps2_backend_llvm_cli run-direct-game|run-direct-boot WORKSPACE RECOMP SOURCE TOOLS COMPILER RUNNER SHA SESSION [OPTIONS...]\n"
                "       ps2_backend_llvm_cli run-direct-game-stream|run-direct-boot-stream (same arguments; live output and guest exit status)\n"
                "       ps2_backend_llvm_cli prepare-disc WORKSPACE DISC RECOMP SOURCE TOOLS COMPILER PROFILE WORKERS TIMEOUT_MS [prepare|existing|reuse|relink|recover]\n"
                "       ps2_backend_llvm_cli prepare-disc-config WORKSPACE DISC BUILD CONFIG SOURCE TOOLS COMPILER PROFILE WORKERS TIMEOUT_MS [prepare|existing|reuse|relink|recover]\n"
                "       ps2_backend_llvm_cli prepare-generation ELF META RECOMP SOURCE TOOLS COMPILER FRESH_DIRECTORY PROFILE WORKERS\n"
                "       ps2_backend_llvm_cli activate-generation ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE GENERATION SHA256\n"
                "       ps2_backend_llvm_cli check-active ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE\n"
                "       ps2_backend_llvm_cli run-active ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE RUNNER RUNNER_SHA256 SESSION MAX_DISPATCHES TIMEOUT_MS\n"
                "       ps2_backend_llvm_cli run-active-live ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE RUNNER RUNNER_SHA256 SESSION MAX_DISPATCHES TIMEOUT_MS MISS_BUDGET WORKERS\n"
                "       ps2_backend_llvm_cli run-active-live-persist (same arguments as run-active-live)\n"
                "       ps2_backend_llvm_cli run-active-data (run-active arguments) PATCH_DIRECTORY PATCH_SHA256 GROUP [GROUP ...]\n"
                "       ps2_backend_llvm_cli run-active-code (same arguments as run-active-data)\n"
                "       ps2_backend_llvm_cli run-active-code-sparse (same arguments as run-active-code)\n"
                "       ps2_backend_llvm_cli run-active-overlay (same arguments as run-active-code)\n"
                "       ps2_backend_llvm_cli run-active-jit (run-active arguments) PATCH_DIRECTORY PATCH_SHA256 BRIDGE BRIDGE_SHA256 GROUP [GROUP ...]\n"
                "       ps2_backend_llvm_cli run-active-combined (run-active arguments) PATCH_DIRECTORY PATCH_SHA256 CODE_GROUP [CODE_GROUP ...] -- RAM_GROUP [RAM_GROUP ...]\n"
                "       ps2_backend_llvm_cli run-active-combined-sparse (same arguments as run-active-combined)\n"
                "       ps2_backend_llvm_cli run-active-combined-jit (run-active arguments) PATCH_DIRECTORY PATCH_SHA256 BRIDGE BRIDGE_SHA256 CODE_GROUP [CODE_GROUP ...] -- RAM_GROUP [RAM_GROUP ...]\n"
                "       ps2_backend_llvm_cli run-active-jit-discover (run-active-jit arguments with MISS_BUDGET after BRIDGE_SHA256)\n"
                "       ps2_backend_llvm_cli run-active-combined-jit-discover (run-active-combined-jit arguments with MISS_BUDGET after BRIDGE_SHA256)\n"
                "       ps2_backend_llvm_cli reconstruct-known-ir ELF RECOMP SOURCE TOOLS MANIFEST MANIFEST_SHA256 FRESH_DIRECTORY TIMEOUT_MS\n"
                "       ps2_backend_llvm_cli reconstruct-ir-backup ELF RECOMP SOURCE TOOLS BACKUP INVENTORY_SHA256 MANIFEST_RELATIVE FRESH_DIRECTORY TIMEOUT_MS\n"
                "       ps2_backend_llvm_cli recover-append ELF META RECOMP SOURCE TOOLS JOURNAL_SHA256\n"
                "       ps2_backend_llvm_cli stage-miss ELF META RECOMP SOURCE TOOLS FRESH_DIRECTORY PC\n"
                "       ps2_backend_llvm_cli link-miss ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE STAGE STAGE_SHA256 FRESH_DIRECTORY WORKERS\n";
            return command == "--help" ? 0 : 2;
        }
        catch (const std::exception& error)
        {
            std::cerr << "Native LLVM emission refused: " << error.what() << '\n';
            return 1;
        }
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    return run(argc, argv);
}
