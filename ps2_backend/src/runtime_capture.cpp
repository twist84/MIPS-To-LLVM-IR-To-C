#include "ps2_backend/runtime_capture.h"
#include "ps2_backend/runtime_report.h"
#include "ps2_backend/runtime_timing.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/projection.h"
#include "ps2_backend/sha256.h"

#include <charconv>
#include <stdexcept>
#include <string_view>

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

        std::string_view header_line(std::string_view& bytes)
        {
            const auto end = bytes.find('\n');
            require(end != bytes.npos && end <= 128, "invalid runtime PPM header");
            const auto line = bytes.substr(0, end);
            bytes.remove_prefix(end + 1);
            return line;
        }

        std::uint64_t dimension(std::string_view text)
        {
            std::uint64_t result{};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
            require(!text.empty() && parsed.ec == std::errc{} &&
                parsed.ptr == text.data() + text.size() && result != 0, "invalid runtime PPM dimension");
            return result;
        }

        std::string_view dimension_token(std::string_view& line)
        {
            const auto first = line.find_first_not_of(" \t\r\v\f");
            require(first != line.npos, "missing runtime PPM dimension");
            line.remove_prefix(first);
            const auto end = line.find_first_of(" \t\r\v\f");
            const auto token = line.substr(0, end);
            line = end == line.npos ? std::string_view{} : line.substr(end);
            return token;
        }
    }

    t_json inspect_runtime_ppm(const std::filesystem::path& path)
    {
        const auto digest = digest_regular_file(path);
        const auto bytes = read_elf_bytes(path);
        c_sha256 sha;
        sha.update(bytes);
        require(digest.size == bytes.size() && digest.sha256 == sha.finish(), "PPM changed during read");
        std::string_view pixels(bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()), bytes.size());
        require(header_line(pixels) == "P6", "expected runtime P6 PPM");
        auto dimensions = header_line(pixels);
        const auto width = dimension(dimension_token(dimensions));
        const auto height = dimension(dimension_token(dimensions));
        require(dimensions.find_first_not_of(" \t\r\v\f") == dimensions.npos &&
            header_line(pixels) == "255", "invalid runtime PPM header");
        // Bound multiplication by the actual payload before multiplying.
        const auto pixel_count = static_cast<std::uint64_t>(pixels.size()) / 3;
        require(pixels.size() % 3 == 0 && width <= pixel_count / height &&
            width * height == pixel_count, "runtime PPM payload size differs");
        require(digest_regular_file(path).sha256 == digest.sha256, "PPM changed after read");
        return t_json{{"width", width}, {"height", height}, {"sha256", digest.sha256}};
    }

    t_json inspect_runtime_capture(const std::filesystem::path& report,
        const std::filesystem::path& provenance, const std::filesystem::path& log,
        const std::filesystem::path& raw, const std::filesystem::path& display,
        std::uint64_t first_dispatch, std::uint64_t last_dispatch)
    {
        auto result = inspect_runtime_timing(report, provenance, log, first_dispatch, last_dispatch);
        result["raw_ppm"] = raw.empty() ? t_json(nullptr) : inspect_runtime_ppm(raw);
        result["display_ppm"] = display.empty() ? t_json(nullptr) : inspect_runtime_ppm(display);
        if (!raw.empty())
        {
            const auto stopped = read_runtime_report(report);
            require(stopped.sha256 == json_text(result.at("report_sha256")), "capture report changed");
            const auto& capture = stopped.data.at("m2_gs_presentation").at("captures").at("gpu_display");
            const auto& image = result.at("raw_ppm");
            require(json_boolean(capture.at("file_written")) &&
                json_unsigned(capture.at("width")) == json_unsigned(image.at("width")) &&
                json_unsigned(capture.at("height")) == json_unsigned(image.at("height")),
                "raw PPM/report mismatch");
        }
        result["schema"] = "ps2-runtime-capture-observation-v1";
        result["limitations"] = {"observational_only_not_matched_baseline",
            "source_revision_not_binary_authentication", "sampled_window_not_exact_dispatch_boundaries",
            "guest_fields_not_unique_rendered_frames", "present_calls_not_display_scanout_measurement",
            "no_frame_time_percentiles_or_audio_underrun_measurement", "no_archive_validation",
            "display_capture_not_bound_to_raw_pixels_or_report_dimensions"};
        require(digest_regular_file(report).sha256 == json_text(result.at("report_sha256")) &&
            digest_regular_file(provenance).sha256 == json_text(result.at("provenance_sha256")) &&
            digest_regular_file(log).sha256 == json_text(result.at("log_sha256")) &&
            (raw.empty() || digest_regular_file(raw).sha256 == json_text(result.at("raw_ppm").at("sha256"))) &&
            (display.empty() || digest_regular_file(display).sha256 == json_text(result.at("display_ppm").at("sha256"))),
            "runtime capture input changed");
        return result;
    }
}
