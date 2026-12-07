#include "ps2_backend/runtime_report.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <stdexcept>
#include <utility>

namespace ps2_backend
{
    namespace
    {
        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        s_runtime_report read_evidence(const std::filesystem::path& path)
        {
            const auto before = digest_regular_file(path);
            const auto bytes = read_elf_bytes(path);
            c_sha256 sha;
            sha.update(bytes);
            require(before.size == bytes.size() && before.sha256 == sha.finish(),
                "runtime evidence changed during read");
            auto data = parse_json(std::string_view(bytes.empty() ? "" :
                reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            require(digest_regular_file(path).sha256 == before.sha256,
                "runtime evidence changed after read");
            return {std::move(data), before.sha256};
        }
    }

    s_runtime_report read_runtime_report(const std::filesystem::path& path)
    {
        auto result = read_evidence(path);
        require(result.data.at("schema") == "ee-game-run-report-v1",
            "unsupported runtime report schema");
        (void)json_unsigned(result.data.at("dispatches"));
        return result;
    }

    t_json read_stopped_runtime_report(const std::filesystem::path& path,
        std::uint64_t max_dispatches)
    {
        const auto report = read_runtime_report(path);
        const auto& data = report.data;
        require(data.at("snapshot_kind") == "stopped" &&
            json_unsigned(data.at("dispatches")) <= max_dispatches &&
            json_array(data.at("gpr_lo")).size() == 32,
            "runner did not produce a valid stopped report");
        return t_json{{"sha256", report.sha256}, {"entry_pc", data.at("entry_pc")},
            {"final_pc", data.at("final_pc")}, {"dispatches", data.at("dispatches")},
            {"exit_reason", data.at("exit_reason")}, {"dispatch_status", data.at("dispatch_status")},
            {"guest_instruction_attempts", data.at("guest_instruction_attempts")}};
    }

    t_json inspect_runtime_observation(const std::filesystem::path& report_path,
        const std::filesystem::path& provenance_path)
    {
        const auto report = read_runtime_report(report_path);
        const auto provenance = read_evidence(provenance_path);
        const auto& data = report.data;
        const auto& source = provenance.data;
        require(data.at("snapshot_kind") == "stopped", "terminal runtime report required");
        require(source.at("schema") == "ee-retail-replay-provenance-v1", "unsupported provenance");
        const auto fields = json_unsigned(data.at("gs_fields_started"));
        const auto& presentation = data.at("m2_gs_presentation");
        require(json_unsigned(presentation.at("guest_fields_started")) == fields,
            "presentation/report field mismatch");
        const auto attempts = json_unsigned(presentation.at("window_present_attempts"));
        const auto valid = json_unsigned(presentation.at("valid_scanout_attempts"));
        const auto successful = json_unsigned(presentation.at("window_present_succeeded"));
        require(successful <= valid && valid <= attempts, "invalid presentation counts");
        (void)json_object(source.at("environment"));
        t_json result{{"schema", "ps2-runtime-report-observation-v1"},
            {"runtime_launch_allowed", false}, {"report_sha256", report.sha256},
            {"provenance_sha256", provenance.sha256},
            {"source_revision", json_text(source.at("git_head"))},
            {"tracked_tree_dirty", json_boolean(source.at("tracked_tree_dirty"))},
            {"pad_replay_configured", json_boolean(source.at("pad0_replay_configured"))},
            {"environment", source.at("environment")},
            {"dispatches", json_unsigned(data.at("dispatches"))}, {"guest_fields_started", fields},
            {"guest_instruction_attempts", json_unsigned(data.at("guest_instruction_attempts"))},
            {"presentation", {{"attempts", attempts}, {"valid_attempts", valid},
                {"successful", successful},
                {"skipped_fields", json_unsigned(presentation.at("skipped_window_fields"))},
                {"gpu_committed_draws", json_unsigned(presentation.at("gpu_committed_draws"))}}},
            {"vu1_worker", data.value("vu1_worker", t_json(nullptr))},
            {"runtime_profile", data.value("runtime_profile", t_json(nullptr))},
            {"limitations", {"observational_only_not_matched_baseline",
                "source_revision_not_binary_authentication",
                "no_timing_or_capture_validation",
                "guest_fields_not_unique_rendered_frames",
                "present_calls_not_display_scanout_measurement"}}};
        require(digest_regular_file(report_path).sha256 == report.sha256 &&
            digest_regular_file(provenance_path).sha256 == provenance.sha256,
            "runtime observation input changed");
        return result;
    }
}
