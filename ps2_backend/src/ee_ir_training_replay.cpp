#include "ps2_backend/ee_ir_training_replay.h"
#include "ps2_backend/ee_ir_profile_receipt.h"
#include "ps2_backend/runtime_report.h"
#include "ps2_backend/inventory.h"
#include "backend_input_detail.h"
#include "backend_detail.h"
#include "backend_digest_detail.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace ps2_backend
{
    namespace
    {
        using backend_detail::require;

        constexpr std::uint64_t k_dispatches = 40000000u;
        constexpr std::uint64_t k_admissions = 91u;
        constexpr std::uint64_t k_trace_lines = 169587u;
        constexpr std::array<const char*, 4> k_images{
            "gs-display.ppm", "gs-upload.ppm", "gs-webgpu.ppm", "gs-webgpu-display.ppm"};

        struct s_replay
        {
            t_json session;
            t_json report;
            t_json comparable;
            std::map<std::filesystem::path, std::string> inputs;
        };

        std::string trace_digest(std::string_view log)
        {
            c_sha256 sha;
            std::uint64_t count = 0;
            for (std::size_t offset = 0; offset < log.size();)
            {
                const auto end = log.find('\n', offset);
                auto line = log.substr(offset, end == log.npos ? log.npos : end - offset);
                offset = end == log.npos ? log.size() : end + 1;
                if (!line.starts_with("dispatch="))
                {
                    continue;
                }
                for (; line.ends_with('\r');)
                {
                    line.remove_suffix(1);
                }
                if (count != 0)
                {
                    constexpr std::array<std::uint8_t, 1> newline{'\n'};
                    sha.update(newline);
                }
                sha.update(std::span<const std::uint8_t>(
                    reinterpret_cast<const std::uint8_t*>(line.data()), line.size()));
                ++count;
            }
            require(count == k_trace_lines, "incomplete deterministic training dispatch trace");
            return sha.finish();
        }

        t_json comparable_arguments(const t_json& receipt)
        {
            auto arguments = receipt.at("runner_arguments");
            const auto& array = json_array(arguments);
            require(array.size() >= 2u && arguments[1] == receipt.at("selection").at("library"),
                "runner selected library differs");
            constexpr std::array<std::string_view, 5> output_prefixes{
                "--report=", "--gs-snapshot=", "--gs-upload-snapshot=",
                "--gs-webgpu-snapshot=", "--hot-expand-dir="};
            arguments[1] = "<instrumentation-library>";
            for (std::size_t i = 2; i < arguments.size(); ++i)
            {
                const auto argument = json_text(arguments[i]);
                for (const auto prefix : output_prefixes)
                {
                    if (argument.starts_with(prefix))
                    {
                        arguments[i] = std::string(prefix);
                        break;
                    }
                }
            }
            return arguments;
        }

        s_replay read_replay(const std::filesystem::path& folder, const t_json& expected_session)
        {
            s_replay result;
            const auto session_path = folder / "session.json";
            const auto receipt = backend_detail::read_authenticated_input(session_path,
                "training session receipt changed");
            require(receipt.sha256 == json_text(expected_session), "training session digest differs");
            result.inputs.emplace(session_path, receipt.sha256);
            result.session = parse_json(receipt.text());
            const auto& data = result.session;
            require(data.at("schema") == "ps2-native-replay-session-v1" &&
                json_unsigned(data.at("exit_code")) == 4u &&
                !json_boolean(data.at("timed_out")) && !json_boolean(data.at("expansion_budget_reached")) &&
                json_unsigned(data.at("max_dispatches")) == k_dispatches &&
                json_unsigned(data.at("miss_budget")) == 128u &&
                json_unsigned(data.at("expanded_functions")) == k_admissions &&
                data.at("code_patch").is_null() && data.at("data_patch").is_null() &&
                data.at("publication").is_null(), "incomplete or unsupported stopped training session");

            const auto report_path = folder / "runner-report.json";
            const auto stopped = read_stopped_runtime_report(report_path, k_dispatches);
            const auto report = read_runtime_report(report_path);
            require(stopped.at("sha256") == report.sha256 && data.at("report") == stopped,
                "stopped training report receipt differs");
            result.inputs.emplace(report_path, report.sha256);
            result.report = report.data;
            auto& projection = result.report;
            require(json_unsigned(projection.at("dispatches")) == k_dispatches &&
                json_unsigned(projection.at("guest_instruction_attempts")) == 12142594038ull &&
                json_unsigned(projection.at("gs_fields_started")) == 2509u &&
                json_unsigned(projection.at("vu1_aot").at("native_runs")) == 382637u &&
                json_unsigned(projection.at("vu1_aot").at("native_pairs")) == 446587399u &&
                json_unsigned(projection.at("vu1_aot").at("interpreter_fallbacks")) == 0u &&
                json_unsigned(projection.at("vu1_worker").at("submitted_jobs")) == 55730u &&
                json_unsigned(projection.at("m2_gs_presentation").at("window_present_succeeded")) == 2509u,
                "unexpected retained gameplay workload");
            for (const auto* key : {"worker_execution_ns", "worker_queue_ns", "controller_wait_ns"})
            {
                (void)json_unsigned(projection.at("vu1_worker").at(key));
                projection.at("vu1_worker").erase(key);
            }

            const auto log_path = folder / "runner.log";
            const auto log = backend_detail::read_authenticated_input(log_path, "training log changed");
            require(log.sha256 == json_text(data.at("log_sha256")), "training log digest differs");
            result.inputs.emplace(log_path, log.sha256);
            const auto trace = trace_digest(log.text());

            t_json images = t_json::object();
            for (const auto* name : k_images)
            {
                const auto path = folder / name;
                const auto digest = digest_regular_file(path);
                require(digest.size > 0, "empty training framebuffer");
                result.inputs.emplace(path, digest.sha256);
                images[name] = digest.sha256;
            }

            auto environment = data.at("runner_environment");
            (void)json_object(environment);
            require(environment.contains("PS2_EE_ORC_OBJECT_CACHE") &&
                json_text(environment.at("PS2_RUNTIME_PROFILE")) == "0" &&
                (!environment.contains("PS2_GS_PACKED_DIRECT") ||
                    json_text(environment.at("PS2_GS_PACKED_DIRECT")) == "0"),
                "unexpected retained training policy");
            environment.erase("PS2_EE_ORC_OBJECT_CACHE");
            const auto& selection = data.at("selection");
            const auto& pointer = selection.at("pointer");
            require(pointer.at("schema") == "ps2-native-active-v1" &&
                json_unsigned(pointer.at("profile")) == 5u,
                "unexpected retained generation selection");
            const auto& admissions = json_array(data.at("ordinary_discovery_admissions"));
            require(admissions.size() == k_admissions, "incomplete stopped training admissions");
            const auto& journal = data.at("ordinary_discovery_journal");
            require(journal.at("schema") == "ee-jit-discovery-v1" &&
                journal.at("identity").at("elf_sha256") == data.at("elf_sha256") &&
                journal.at("identity").at("patch") == "none", "training discovery identity differs");

            result.comparable = {{"report", projection}, {"trace_sha256", trace}, {"images", images},
                {"environment", environment}, {"arguments", comparable_arguments(data)},
                {"admissions", data.at("ordinary_discovery_admissions")}, {"journal", journal},
                {"elf_sha256", data.at("elf_sha256")}, {"metadata", pointer.at("metadata")}};
            return result;
        }

        void recheck(const s_replay& replay)
        {
            for (const auto& [path, expected] : replay.inputs)
            {
                require(digest_regular_file(path).sha256 == expected, "stopped replay evidence changed");
            }
        }
    }

    t_json compare_ee_ir_training_replays(const t_json& profile_receipt,
        const std::filesystem::path& reference, const std::filesystem::path& training)
    {
        const auto identity_sha256 = ee_ir_profile_identity(profile_receipt);
        const auto& identity = profile_receipt.at("identity");
        const auto& ref_hash = profile_receipt.at("reference_session_sha256");
        const auto& train_hash = profile_receipt.at("training_session_sha256");
        require(ref_hash != train_hash, "training session must be distinct");
        const auto control = read_replay(reference, ref_hash);
        const auto candidate = read_replay(training, train_hash);
        const auto& ref = control.session;
        const auto& run = candidate.session;
        require(ref.at("elf_sha256") == identity.at("elf_sha256") &&
            run.at("elf_sha256") == identity.at("elf_sha256") &&
            ref.at("selection").at("pointer").at("generation_sha256") == identity.at("generation_sha256") &&
            run.at("selection").at("library_sha256") == identity.at("training_library_sha256") &&
            run.at("orc_bridge_sha256") == identity.at("training_bridge_sha256") &&
            run.at("runner_sha256") == identity.at("training_runner_sha256"),
            "stopped training receipt binary identity differs");
        const bool orc = json_text(identity.at("kind")) == "orc-ir";
        require(orc ? ref.at("orc_bridge_sha256") != run.at("orc_bridge_sha256") :
            ref.at("selection").at("library_sha256") != run.at("selection").at("library_sha256"),
            "training instrumentation binary is not distinct");
        require(control.comparable == candidate.comparable, "stopped training workload diverged");
        recheck(control);
        recheck(candidate);
        return {{"schema", "ps2-ee-ir-training-replay-observation-v1"},
            {"identity_sha256", identity_sha256}, {"reference_session_sha256", ref_hash},
            {"training_session_sha256", train_hash},
            {"reference_report_sha256", ref.at("report").at("sha256")},
            {"training_report_sha256", run.at("report").at("sha256")},
            {"trace_sha256", candidate.comparable.at("trace_sha256")},
            {"framebuffers", candidate.comparable.at("images")},
            {"dispatches", k_dispatches}, {"admissions", k_admissions},
            {"matched_retained_workload", true}, {"runtime_launch_allowed", false},
            {"profile_qualified", false}};
    }
}
