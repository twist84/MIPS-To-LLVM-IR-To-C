#include "ps2_backend/runtime_timing.h"
#include "ps2_backend/runtime_report.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace ps2_backend
{
    namespace
    {
        struct s_sample
        {
            std::uint64_t dispatches{}, fields{};
            double elapsed{}, native{}, report{}, iop{}, compile_wait{};
        };

        void require(bool condition, const char* message)
        {
            if (!condition)
            {
                throw std::runtime_error(message);
            }
        }

        std::string_view field(std::string_view& line, std::string_view prefix)
        {
            require(line.starts_with(prefix), "invalid EE timing record");
            line.remove_prefix(prefix.size());
            const auto end = line.find(' ');
            const auto value = line.substr(0, end);
            require(!value.empty(), "missing EE timing field");
            line = end == line.npos ? std::string_view{} : line.substr(end + 1);
            return value;
        }

        std::uint64_t integer(std::string_view text)
        {
            std::uint64_t result{};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
            require(!text.empty() && parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size(),
                "invalid EE timing counter");
            return result;
        }

        double milliseconds(std::string_view text)
        {
            const auto dot = text.find('.');
            const auto digits = [](std::string_view part)
            {
                return !part.empty() && std::all_of(part.begin(), part.end(),
                    [](char ch) { return ch >= '0' && ch <= '9'; });
            };
            require(digits(text.substr(0, dot)) && (dot == text.npos || digits(text.substr(dot + 1))),
                "invalid EE timing milliseconds");
            double result{};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result,
                std::chars_format::fixed);
            require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() &&
                std::isfinite(result), "invalid EE timing milliseconds");
            return result;
        }

        s_sample parse_sample(std::string_view line)
        {
            s_sample sample;
            sample.dispatches = integer(field(line, "dispatched="));
            if (line.starts_with("pc="))
            {
                (void)field(line, "pc=");
            }
            sample.elapsed = milliseconds(field(line, "elapsed_ms="));
            sample.native = milliseconds(field(line, "native_ms="));
            sample.report = milliseconds(field(line, "report_ms="));
            (void)field(line, "slowest_native_pc=");
            (void)milliseconds(field(line, "slowest_native_ms="));
            sample.iop = milliseconds(field(line, "iop_ms="));
            sample.compile_wait = milliseconds(field(line, "compile_wait_ms="));
            sample.fields = integer(field(line, "fields="));
            require(line.empty(), "unexpected EE timing fields");
            return sample;
        }

        bool monotonic(const s_sample& before, const s_sample& after)
        {
            return before.dispatches <= after.dispatches && before.fields <= after.fields &&
                before.elapsed <= after.elapsed && before.native <= after.native &&
                before.report <= after.report && before.iop <= after.iop &&
                before.compile_wait <= after.compile_wait;
        }

        t_json interval(const s_sample& first, const s_sample& last)
        {
            require(monotonic(first, last), "nonmonotonic EE timing interval");
            const auto elapsed = last.elapsed - first.elapsed;
            const auto seconds = elapsed / 1000.0;
            require(seconds > 0.0, "nonpositive elapsed interval");
            const auto dispatches = last.dispatches - first.dispatches;
            const auto fields = last.fields - first.fields;
            const auto field_rate = static_cast<double>(fields) / seconds;
            const auto dispatch_rate = static_cast<double>(dispatches) / seconds;
            require(std::isfinite(field_rate) && std::isfinite(dispatch_rate), "EE timing rate overflow");
            return t_json{{"first_dispatch", first.dispatches}, {"last_dispatch", last.dispatches},
                {"first_field", first.fields}, {"last_field", last.fields},
                {"dispatches", dispatches}, {"fields", fields}, {"elapsed_ms", elapsed},
                {"native_ms", last.native - first.native}, {"report_ms", last.report - first.report},
                {"iop_ms", last.iop - first.iop}, {"compile_wait_ms", last.compile_wait - first.compile_wait},
                {"guest_fields_per_second", field_rate}, {"dispatches_per_second", dispatch_rate}};
        }
    }

    t_json inspect_runtime_timing(const std::filesystem::path& report,
        const std::filesystem::path& provenance, const std::filesystem::path& log,
        std::uint64_t first_dispatch, std::uint64_t last_dispatch)
    {
        require(first_dispatch < last_dispatch, "invalid dispatch window");
        auto observation = inspect_runtime_observation(report, provenance);
        const auto digest = digest_regular_file(log);
        const auto bytes = read_elf_bytes(log);
        c_sha256 sha;
        sha.update(bytes);
        require(digest.size == bytes.size() && digest.sha256 == sha.finish(), "timing log changed during read");
        const std::string_view text(bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()), bytes.size());
        constexpr std::string_view progress = "EE progress: ";
        constexpr std::string_view timing = "EE timing: ";
        std::optional<s_sample> previous, first, last, terminal;
        std::uint64_t progress_count{};
        t_json aspects = t_json::array();
        constexpr std::string_view aspect_prefix = "[gpu] display aspect=";
        for (std::size_t offset = 0; offset < text.size();)
        {
            const auto end = text.find('\n', offset);
            auto line = text.substr(offset, end == text.npos ? text.npos : end - offset);
            offset = end == text.npos ? text.size() : end + 1;
            // Match historical aspect markers exactly, with optional CRLF.
            // Ultrawide values emitted by newer runners are retained too.
            auto aspect_line = line;
            if (aspect_line.ends_with('\r'))
            {
                aspect_line.remove_suffix(1);
            }
            if (aspect_line.starts_with(aspect_prefix))
            {
                const auto aspect = aspect_line.substr(aspect_prefix.size());
                if (aspect == "4:3" || aspect == "16:9" || aspect == "native" ||
                    aspect == "1:1" || aspect == "21:9" || aspect == "32:9")
                {
                    aspects.push_back(std::string(aspect));
                }
            }
            const auto trim = line.find_last_not_of(" \t\r\v\f");
            line = trim == line.npos ? std::string_view{} : line.substr(0, trim + 1);
            const bool final = line.starts_with(timing);
            if (!final && !line.starts_with(progress))
            {
                continue;
            }
            require(!terminal.has_value(), "EE timing record after terminal record");
            const auto sample = parse_sample(line.substr(final ? timing.size() : progress.size()));
            require(!previous || monotonic(*previous, sample), "nonmonotonic or mixed-run EE timing records");
            if (!first && sample.dispatches >= first_dispatch)
            {
                first = sample;
            }
            if (!last && sample.dispatches >= last_dispatch)
            {
                last = sample;
            }
            previous = sample;
            if (final)
            {
                terminal = sample;
            }
            else
            {
                ++progress_count;
            }
        }
        require(terminal.has_value(), "expected exactly one terminal EE timing record");
        require(terminal->dispatches == json_unsigned(observation.at("dispatches")) &&
            terminal->fields == json_unsigned(observation.at("guest_fields_started")), "timing/report mismatch");
        observation["whole_run"] = interval({}, *terminal);
        observation["late_window"] = first && last && first->dispatches < last->dispatches ?
            interval(*first, *last) : t_json(nullptr);
        const auto successful = json_unsigned(observation.at("presentation").at("successful"));
        const auto present_rate = static_cast<double>(successful) * 1000.0 / terminal->elapsed;
        require(std::isfinite(present_rate), "presentation rate overflow");
        observation["presentation"]["successful_calls_per_second"] = present_rate;
        observation["schema"] = "ps2-runtime-timing-observation-v1";
        observation["log_sha256"] = digest.sha256;
        observation["progress_samples"] = progress_count;
        observation["aspect_transitions"] = std::move(aspects);
        observation["requested_dispatch_window"] = {first_dispatch, last_dispatch};
        observation["limitations"] = {"observational_only_not_matched_baseline",
            "source_revision_not_binary_authentication", "sampled_window_not_exact_dispatch_boundaries",
            "guest_fields_not_unique_rendered_frames", "present_calls_not_display_scanout_measurement",
            "no_frame_time_percentiles_or_audio_underrun_measurement", "no_archive_or_capture_validation"};
        require(digest_regular_file(log).sha256 == digest.sha256 &&
            digest_regular_file(report).sha256 == json_text(observation.at("report_sha256")) &&
            digest_regular_file(provenance).sha256 == json_text(observation.at("provenance_sha256")),
            "runtime timing input changed");
        return observation;
    }
}
