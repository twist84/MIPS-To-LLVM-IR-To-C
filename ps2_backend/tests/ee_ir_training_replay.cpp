#include "ps2_backend/ee_ir_training_replay.h"
#include "ps2_backend/runtime_report.h"
#include "ps2_backend/inventory.h"
#include "../src/backend_digest_detail.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <system_error>

namespace
{
    using ps2_backend::t_json;
    namespace fs = std::filesystem;

    void require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    template<typename t_callback>
    void refused(t_callback callback)
    {
        bool rejected = false;
        try
        {
            callback();
        }
        catch (const std::exception&)
        {
            rejected = true;
        }
        require(rejected, "invalid stopped replay accepted");
    }

    t_json receipt()
    {
        const std::string hash(64, 'a');
        return {
            {"schema", "ps2-ee-ir-profile-v1"},
            {"identity", {
                {"kind", "aot-ir"}, {"llvm_version", "22.1.8"}, {"sdk_sha256", hash},
                {"target_triple", "x86_64-pc-windows-msvc"}, {"target_cpu", "generic"},
                {"target_features", ""}, {"instrumentation_policy", "clang-ir-atomic-v1"},
                {"pipeline_sha256", hash}, {"input_inventory_sha256", hash}, {"elf_sha256", hash},
                {"generation_sha256", hash}, {"training_library_sha256", hash},
                {"training_bridge_sha256", hash}, {"training_runner_sha256", hash},
                {"modules", t_json::array({
                    {{"symbol", "ee_fn_00000004"}, {"ir_sha256", hash}, {"instrumented_ir_sha256", hash}, {"functions", t_json::array({
                        {{"name", "ee_fn_00000004"}, {"cfg_hash", 7u}, {"counter_count", 2u}, {"value_site_counts", t_json::array({0u, 0u, 0u})}}})}},
                    {{"symbol", "ee_fn_00000008"}, {"ir_sha256", hash}, {"instrumented_ir_sha256", hash}, {"functions", t_json::array({
                        {{"name", "ee_fn_00000008"}, {"cfg_hash", 8u}, {"counter_count", 3u}, {"value_site_counts", t_json::array({0u, 0u, 0u})}}})}}
                })}
            }},
            {"reference_session_sha256", hash}, {"training_session_sha256", std::string(64, 'b')},
            {"raw_profile_sha256s", t_json::array({hash})}, {"indexed_profile_sha256", hash}
        };
    }


    void write(const fs::path& path, const std::string& bytes)
    {
        std::ofstream stream(path, std::ios::binary);
        stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        stream.close();
        require(static_cast<bool>(stream), "fixture write failed");
    }

    std::string hash(const fs::path& path)
    {
        return ps2_backend::digest_regular_file(path).sha256;
    }

    t_json make_replay(const fs::path& folder, const t_json& identity, bool training)
    {
        require(fs::create_directory(folder), "fixture directory already exists");
        t_json report{{"schema", "ee-game-run-report-v1"}, {"snapshot_kind", "stopped"},
            {"dispatches", 40000000u}, {"gpr_lo", t_json(std::vector<unsigned>(32, 0))},
            {"entry_pc", 4u}, {"final_pc", 8u}, {"exit_reason", "budget"}, {"dispatch_status", 4u},
            {"guest_instruction_attempts", 12142594038ull}, {"gs_fields_started", 2509u},
            {"vu1_aot", {{"native_runs", 382637u}, {"native_pairs", 446587399u}, {"interpreter_fallbacks", 0u}}},
            {"vu1_worker", {{"submitted_jobs", 55730u}, {"worker_execution_ns", training ? 2u : 1u},
                {"worker_queue_ns", 2u}, {"controller_wait_ns", 3u}}},
            {"m2_gs_presentation", {{"window_present_succeeded", 2509u}}}};
        write(folder / "runner-report.json", report.dump());
        std::string log;
        for (unsigned i = 0; i < 169587u; ++i)
        {
            log += "dispatch=1 pc=0x00000004";
            log += training ? "\r\n" : "\n";
        }
        write(folder / "runner.log", log);
        for (const auto* image : {"gs-display.ppm", "gs-upload.ppm", "gs-webgpu.ppm", "gs-webgpu-display.ppm"})
        {
            write(folder / image, "synthetic framebuffer");
        }
        const std::string library = training ? "training.dll" : "reference.dll";
        t_json admissions = t_json::array();
        for (unsigned i = 0; i < 91u; ++i)
        {
            admissions.push_back(i);
        }
        t_json session{{"schema", "ps2-native-replay-session-v1"}, {"exit_code", 4u},
            {"timed_out", false}, {"expansion_budget_reached", false}, {"max_dispatches", 40000000u},
            {"miss_budget", 128u}, {"expanded_functions", 91u}, {"code_patch", nullptr},
            {"data_patch", nullptr}, {"publication", nullptr},
            {"report", ps2_backend::read_stopped_runtime_report(folder / "runner-report.json", 40000000u)},
            {"log_sha256", hash(folder / "runner.log")},
            {"runner_environment", {{"PS2_EE_ORC_OBJECT_CACHE", training ? "train-cache" : "ref-cache"},
                {"PS2_RUNTIME_PROFILE", "0"}}},
            {"runner_arguments", t_json::array({"game.elf", library, training ? "--report=train" : "--report=ref"})},
            {"ordinary_discovery_admissions", admissions},
            {"ordinary_discovery_journal", {{"schema", "ee-jit-discovery-v1"},
                {"identity", {{"elf_sha256", identity.at("elf_sha256")}, {"patch", "none"}}},
                {"entries", admissions}}},
            {"elf_sha256", identity.at("elf_sha256")},
            {"selection", {{"library", library}, {"library_sha256", training ?
                identity.at("training_library_sha256") : t_json(std::string(64, 'f'))},
                {"pointer", {{"schema", "ps2-native-active-v1"}, {"profile", 5u}, {"metadata", "meta.json"},
                    {"generation_sha256", identity.at("generation_sha256")}}}}},
            {"orc_bridge_sha256", identity.at("training_bridge_sha256")},
            {"runner_sha256", identity.at("training_runner_sha256")}};
        write(folder / "session.json", session.dump());
        return session;
    }

    void test_replays(const fs::path& root)
    {
        auto candidate = receipt();
        const auto reference = root / "ref";
        const auto training = root / "train";
        make_replay(reference, candidate.at("identity"), false);
        const auto original = make_replay(training, candidate.at("identity"), true);
        candidate["reference_session_sha256"] = hash(reference / "session.json");
        candidate["training_session_sha256"] = hash(training / "session.json");
        const auto inspect = [&]
        {
            return ps2_backend::compare_ee_ir_training_replays(candidate, reference, training);
        };
        const auto result = inspect();
        require(result.at("matched_retained_workload") == true && result.at("profile_qualified") == false &&
            result.at("runtime_launch_allowed") == false, "stopped workload observation differs");

        const auto replace_session = [&](const t_json& data)
        {
            write(training / "session.json", data.dump());
            candidate["training_session_sha256"] = hash(training / "session.json");
        };
        for (const auto* key : {"timed_out", "expansion_budget_reached"})
        {
            auto changed = original;
            changed[key] = true;
            replace_session(changed);
            refused(inspect);
        }
        auto changed = original;
        changed["ordinary_discovery_admissions"][0] = 999u;
        replace_session(changed);
        refused(inspect);
        changed = original;
        changed["runner_environment"]["PS2_RUNTIME_PROFILE"] = "1";
        replace_session(changed);
        refused(inspect);
        changed = original;
        changed["runner_arguments"][0] = "other.elf";
        replace_session(changed);
        refused(inspect);
        changed = original;
        changed["orc_bridge_sha256"] = std::string(64, 'd');
        replace_session(changed);
        refused(inspect);
        replace_session(original);
        write(training / "gs-display.ppm", "different frame");
        refused(inspect);
        write(training / "gs-display.ppm", "synthetic framebuffer");
        write(training / "runner.log", "truncated");
        refused(inspect);
    }
}

int main()
{
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("ee-ir-replay-" + std::to_string(nonce));
    bool created = false;
    int result = 1;
    try
    {
        created = fs::create_directory(root);
        require(created, "fixture root already exists");
        // Windows TEMP can use an 8.3 alias or non-canonical casing.
        // Supply the canonical spelling of our own newly created fixture;
        // production inventory admission continues to reject redirected paths.
        test_replays(fs::canonical(root));
        std::cout << "EE IR stopped training replay checks passed\n";
        result = 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
    }
    if (created)
    {
        std::error_code error;
        fs::remove_all(root, error);
        if (error)
        {
            result = 1;
        }
    }
    return result;
}
