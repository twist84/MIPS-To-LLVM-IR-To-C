#include "archive_detail.h"
#include "ps2_backend/inventory.h"
#include <archive_entry.h>

#include <array>
#include <fstream>
#include <memory>
#include "ps2_backend/runtime_capture.h"
#include "ps2_backend/sha256.h"
#include <set>

namespace ps2_backend::archive_detail
{
    // The runtime observation archive is a separate format and policy.
    // Archive names never select output destinations: only these five
    // exact, root-level evidence members may be staged.
    ps2_backend::t_json observe_runtime_archive(const std::filesystem::path& raw_archive,
        std::string_view expected, const std::filesystem::path& raw_scratch,
        std::uint64_t first_dispatch, std::uint64_t last_dispatch)
    {
        const auto input = std::filesystem::absolute(raw_archive).lexically_normal();
        const auto scratch = std::filesystem::absolute(raw_scratch).lexically_normal();
        require(first_dispatch < last_dispatch, "invalid dispatch window");
        require(ps2_backend::valid_sha256(expected), "invalid archive SHA-256");
        const auto digest = ps2_backend::digest_regular_file(input);
        require(digest.sha256 == expected && digest.size <= max_total,
            "archive identity or size mismatch");
        ps2_backend::require_fresh_ir_backup_directory(scratch);
        const std::set<std::string> selected{"first-boot.json", "replay-provenance.json",
            "boot.log", "gs-webgpu.ppm", "gs-webgpu-display.ppm"};
        std::unique_ptr<struct archive, s_reader_deleter> reader(archive_read_new());
        require(static_cast<bool>(reader), "cannot allocate archive reader");
        check_archive(archive_read_support_filter_none(reader.get()), reader.get());
        // Require the ZIP central directory, not the streaming ZIP fallback.
        check_archive(archive_read_support_format_zip_seekable(reader.get()), reader.get());
#ifdef _WIN32
        check_archive(archive_read_open_filename_w(reader.get(), input.c_str(), 65536), reader.get());
#else
        check_archive(archive_read_open_filename(reader.get(), input.c_str(), 65536), reader.get());
#endif
        require(std::filesystem::create_directory(scratch), "archive scratch directory appeared");
        try
        {
            std::map<std::string, s_path_record> seen;
            std::map<std::string, std::string> staged;
            std::uint64_t total{};
            std::size_t entries{};
            std::array<std::uint8_t, 65536> buffer{};
            for (;;)
            {
                struct archive_entry* entry = nullptr;
                const auto status = archive_read_next_header(reader.get(), &entry);
                if (status == ARCHIVE_EOF)
                {
                    break;
                }
                check_archive(status, reader.get());
                require(entry && ++entries <= max_entries, "too many archive entries");
                require(!archive_entry_hardlink(entry) && !archive_entry_symlink(entry) &&
                    archive_entry_is_encrypted(entry) == 0 && archive_entry_sparse_count(entry) == 0,
                    "linked, encrypted or sparse archive entry");
                const auto type = archive_entry_filetype(entry);
                const bool directory = type == AE_IFDIR;
                require(directory || type == AE_IFREG, "unsupported archive entry type");
                const auto* name = archive_entry_pathname_utf8(entry);
                require(name, "archive path is not UTF-8");
                (void)register_path(name, directory, seen);
                require(archive_entry_size_is_set(entry) && archive_entry_size(entry) >= 0,
                    "missing archive entry size");
                const auto size = static_cast<std::uint64_t>(archive_entry_size(entry));
                require(size <= max_file && size <= max_total - total && (!directory || size == 0),
                    "archive expansion limit or nonempty directory");
                total += size;
                const auto member = selected.find(name);
                const bool retain = member != selected.end();
                require(!retain || !directory, "expected regular runtime evidence member");
                std::ofstream stream;
                ps2_backend::c_sha256 sha;
                if (retain)
                {
                    // Use the fixed allowlist value, never the raw entry name.
                    const auto output = scratch / *member;
                    require(!std::filesystem::exists(output) &&
                        !std::filesystem::is_symlink(std::filesystem::symlink_status(output)),
                        "runtime evidence output appeared");
                    stream.open(output, std::ios::binary);
                    require(static_cast<bool>(stream), "cannot create runtime evidence");
                }
                std::uint64_t read{};
                for (;;)
                {
                    const auto count = archive_read_data(reader.get(), buffer.data(), buffer.size());
                    require(count >= 0, "archive payload read or CRC validation failed");
                    if (count == 0)
                    {
                        break;
                    }
                    const auto bytes = static_cast<std::uint64_t>(count);
                    require(bytes <= size - read && bytes <= buffer.size(), "archive payload exceeds size");
                    if (retain)
                    {
                        sha.update(std::span<const std::uint8_t>(buffer.data(), static_cast<std::size_t>(bytes)));
                        stream.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(count));
                        require(static_cast<bool>(stream), "runtime evidence write failed");
                    }
                    read += bytes;
                }
                require(read == size, "archive payload size mismatch");
                if (retain)
                {
                    stream.close();
                    require(static_cast<bool>(stream), "runtime evidence close failed");
                    const auto hash = sha.finish();
                    require(ps2_backend::digest_regular_file(scratch / *member).sha256 == hash,
                        "staged runtime evidence differs");
                    require(staged.emplace(*member, hash).second, "duplicate runtime evidence");
                }
            }
            require(archive_read_has_encrypted_entries(reader.get()) <= 0 &&
                staged.contains("first-boot.json") && staged.contains("replay-provenance.json") &&
                staged.contains("boot.log"), "missing runtime evidence or encrypted archive");
            check_archive(archive_read_close(reader.get()), reader.get());
            const auto optional = [&](const char* name)
            {
                return staged.contains(name) ? scratch / name : std::filesystem::path{};
            };
            auto result = ps2_backend::inspect_runtime_capture(scratch / "first-boot.json",
                scratch / "replay-provenance.json", scratch / "boot.log",
                optional("gs-webgpu.ppm"), optional("gs-webgpu-display.ppm"),
                first_dispatch, last_dispatch);
            require(result.at("report_sha256") == staged.at("first-boot.json") &&
                result.at("provenance_sha256") == staged.at("replay-provenance.json") &&
                result.at("log_sha256") == staged.at("boot.log") &&
                (!staged.contains("gs-webgpu.ppm") ||
                    result.at("raw_ppm").at("sha256") == staged.at("gs-webgpu.ppm")) &&
                (!staged.contains("gs-webgpu-display.ppm") ||
                    result.at("display_ppm").at("sha256") == staged.at("gs-webgpu-display.ppm")),
                "runtime archive evidence changed during analysis");
            const auto closing = ps2_backend::digest_regular_file(input);
            require(closing.sha256 == expected && closing.size == digest.size, "runtime archive changed");
            result["schema"] = "ps2-runtime-archive-observation-v1";
            result["archive_sha256"] = digest.sha256;
            result["archive_size"] = digest.size;
            result["archive_entries"] = entries;
            result["expanded_bytes"] = total;
            result["evidence_member_hashes"] = staged;
            result["limitations"] = {"observational_only_not_matched_baseline",
                "source_revision_not_binary_authentication", "sampled_window_not_exact_dispatch_boundaries",
                "guest_fields_not_unique_rendered_frames", "present_calls_not_display_scanout_measurement",
                "no_frame_time_percentiles_or_audio_underrun_measurement",
                "display_capture_not_bound_to_raw_pixels_or_report_dimensions"};
            std::filesystem::remove_all(scratch);
            require(!std::filesystem::exists(scratch), "runtime evidence cleanup failed");
            return result;
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove_all(scratch, ignored);
            throw;
        }
    }
}
