#include "ps2_backend/direct.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/session.h"
#include "ps2_backend/process.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/iop_catalogue.h"
#include "ps2_backend/file_lock.h"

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
        struct s_descriptor
        {
            std::string_view name, kind, initial, help, choices;
        };

        struct s_direct_option
        {
            std::string_view group;
            const s_descriptor* descriptor;
        };

        // Port of the legacy Direct option catalogue. Shared descriptors keep
        // the three tools consistent; array order is the legacy argv order.
        constexpr s_descriptor option_elf{"elf", "positional", "",
            "Path to the PS2 executable.", ""};
        constexpr s_descriptor option_work_dir{"--work-dir", "required-directory", "generated/<ELF_ID>/ee",
            "Directory for the generated translation cache.", ""};
        constexpr s_descriptor option_report{"--report", "required-output", "runtime/<ELF_ID>/first-boot.json",
            "Write a JSON summary to this path.", ""};
        constexpr s_descriptor option_expansion_passes{"--expansion-passes", "value", "2",
            "Maximum auto-expansion passes (1–64).", ""};
        constexpr s_descriptor option_expansion_per_pass{"--expansion-per-pass", "value", "128",
            "Maximum new functions per pass (1–1024).", ""};
        constexpr s_descriptor option_replay_after_expand{"--replay-after-expand", "flag", "",
            "Legacy mode: restart the game after each cache miss rather than resuming its live state.", ""};
        constexpr s_descriptor option_live_full_relink{"--live-full-relink", "flag", "",
            "Disable fast overlays; relink the entire translated library at every live miss.", ""};
        constexpr s_descriptor option_no_recompile{"--no-recompile", "flag", "",
            "Reuse compiled guest code without rebuilding it.", ""};
        constexpr s_descriptor option_quick_probe{"--quick-probe", "flag", "",
            "Use the last expansion pass as the final report. Skips traced replay.", ""};
        constexpr s_descriptor option_ll_progress{"--ll-progress", "flag", "",
            "Show the live LLVM IR file count on a terminal.", ""};
        constexpr s_descriptor option_driver{"--driver", "file", "",
            "Override the Python translation driver.", ""};
        constexpr s_descriptor option_gs_snapshot{"--gs-snapshot", "output", "",
            "Save the configured guest display buffer as a PPM.", ""};
        constexpr s_descriptor option_gs_upload_snapshot{"--gs-upload-snapshot", "output", "",
            "Save the last completed GS upload as a PPM.", ""};
        constexpr s_descriptor option_gs_webgpu_snapshot{"--gs-webgpu-snapshot", "output", "",
            "Save a native WebGPU raster as a PPM.", ""};
        constexpr s_descriptor option_speed_percent{"--speed-percent", "value", "",
            "WebGPU window pacing target. Zero is unlimited.", ""};
        constexpr s_descriptor option_gs_webgpu_window{"--gs-webgpu-window", "flag", "",
            "Open the raylib/WebGPU game window on Windows.", ""};
        constexpr s_descriptor option_disc_folder{"--disc-folder", "directory", "",
            "Mount the extracted disc folder for HLE.", ""};
        constexpr s_descriptor option_disc_image{"--disc-image", "file", "",
            "Attach a raw 2048-byte-sector ISO to CDVD.", ""};
        constexpr s_descriptor option_iop_irx{"--iop-irx", "repeat", "",
            "Load IRX modules in dependency order. Enter one path per line.", ""};
        constexpr s_descriptor option_iop_start_all{"--iop-start-all", "flag", "",
            "Start each loaded IRX. By default, only the last starts.", ""};
        constexpr s_descriptor option_iop_quantum{"--iop-quantum", "value", "256",
            "Maximum R3000 instructions per SIF poll.", ""};
        constexpr s_descriptor option_disc_root{"--disc-root", "directory", "",
            "Disc catalog root. Defaults to the ELF directory.", ""};
        constexpr s_descriptor option_no_iop_catalog{"--no-iop-catalog", "flag", "",
            "Skip IOP disc catalog discovery.", ""};
        constexpr s_descriptor option_iop_auto_irx{"--iop-auto-irx", "repeat", "",
            "Resolve disc IRX names in provider-first order. Enter one per line.", ""};
        constexpr s_descriptor option_iop_irx_list{"--iop-irx-list", "file", "",
            "Read ordered IRX paths from a UTF-8 file.", ""};
        constexpr s_descriptor option_max_dispatches{"--max-dispatches", "value", "10000",
            "Maximum native function dispatches.", ""};
        constexpr s_descriptor option_loop_budget{"--loop-budget", "value", "0",
            "Guest loop watchdog budget. Zero disables it.", ""};
        constexpr s_descriptor option_loop_yield_resumes{"--loop-yield-resumes", "value", "0",
            "Resume after watchdog yields. Requires a positive loop budget.", ""};
        constexpr s_descriptor option_sif_poll_limit{"--sif-poll-limit", "value", "0",
            "Stop after repeated unchanged SIF SMFLAG reads. Zero disables this limit.", ""};
        constexpr s_descriptor option_entry{"--entry", "value", "",
            "Override the EE entry address, for example 0x00100008.", ""};
        constexpr s_descriptor option_stack{"--stack", "value", "",
            "Initial EE stack pointer, for example 0x01fff000.", ""};
        constexpr s_descriptor option_ee_clock{"--ee-clock", "value", "reference-compat",
            "Choose the EE compatibility clock mode.", "16:reference-compat3:off"};
        constexpr s_descriptor option_kseg_ram{"--kseg-ram", "flag", "",
            "Enable direct-mapped EE RAM aliases.", ""};
        constexpr s_descriptor option_hle_startup{"--hle-startup", "flag", "",
            "Handle supported startup calls in the host.", ""};
        constexpr s_descriptor option_memcard_discard_writes{"--memcard-discard-writes", "flag", "",
            "Keep memory card changes in memory for this replay.", ""};
        constexpr s_descriptor option_kernel_ram{"--kernel-ram", "file", "",
            "Load a captured 512 KiB EE kernel RAM image.", ""};
        constexpr s_descriptor option_max_expansion_dispatches{"--max-expansion-dispatches", "value", "",
            "Override the headless expansion dispatch limit.", ""};
        constexpr s_descriptor option_max_replay_dispatches{"--max-replay-dispatches", "value", "",
            "Override the final traced replay dispatch limit.", ""};
        constexpr s_descriptor option_timeout_seconds{"--timeout-seconds", "value", "10",
            "Hard wall-time limit for each replay.", ""};
        constexpr s_descriptor option_build_dir{"--build-dir", "directory", "build",
            "Directory containing the built host tools.", ""};
        constexpr s_descriptor option_config{"--config", "value", "Release",
            "CMake build configuration.", "5:Debug7:Release14:RelWithDebInfo10:MinSizeRel"};
        constexpr s_descriptor option_functions{"--functions", "value", "entry",
            "Translate entry, all functions, or a positive function cap.", ""};
        constexpr s_descriptor option_extra_functions{"--extra-functions", "value", "",
            "Comma-separated guest PCs to translate.", ""};
        constexpr s_descriptor option_auto_expand_table{"--auto-expand-table", "value", "24",
            "Maximum sibling function pointers prefetched per replay.", ""};
        constexpr s_descriptor option_pdb{"--pdb", "flag", "",
            "Generate a Windows PDB with Clang/LLD.", ""};
        constexpr s_descriptor option_emit_opt{"--emit-opt", "value", "0",
            "LLVM native object optimization level.", "1:01:11:21:3"};
        constexpr s_descriptor option_emit_jobs{"--emit-jobs", "value", "2",
            "Parallel LLVM object emission jobs.", ""};
        constexpr s_descriptor option_relink_existing{"--relink-existing", "flag", "",
            "Relink the existing native objects.", ""};
        constexpr s_descriptor option_trace_instructions{"--trace-instructions", "output", "",
            "Write a bounded native guest instruction trace.", ""};
        constexpr s_descriptor option_trace_instructions_window{"--trace-instructions-window", "value", "",
            "Limit instruction tracing to START:END.", ""};
        constexpr s_descriptor option_trace_entry{"--trace-entry", "value", "",
            "Trace arguments and pointed-to words at this guest PC.", ""};
        constexpr s_descriptor option_watch_word{"--watch-word", "value", "",
            "Report changes to the guest word at this address.", ""};
        constexpr s_descriptor option_trace_v0{"--trace-v0", "value", "",
            "Trace low-64-bit V0 changes within START:END.", ""};
        constexpr s_descriptor option_trace_store{"--trace-store", "value", "",
            "Trace stores overlapping the guest word at this address.", ""};
        constexpr s_descriptor option_work_dir_required{"--work-dir", "directory", "generated/<ELF_ID>/ee",
            "Directory for the generated translation cache.", ""};
        constexpr s_descriptor option_report_required{"--report", "output", "",
            "Write a JSON summary to this path.", ""};
        constexpr s_descriptor option_auto_expand{"--auto-expand", "value", "0",
            "Maximum new functions (0–1024); pauses and resumes live by default.", ""};
        constexpr s_descriptor option_replay_after_expand_required{"--replay-after-expand", "flag", "",
            "Use legacy restart after each cache miss instead of live resume.", ""};
        constexpr s_descriptor option_live_full_relink_required{"--live-full-relink", "flag", "",
            "Relink the full game library after each live cache miss instead of loading fast overlays.", ""};
        constexpr s_descriptor option_link_only{"--link-only", "flag", "",
            "Build the translated library without running the game.", ""};
        constexpr s_descriptor option_trace{"--trace", "flag", "",
            "Print guest PCs and dispatch results.", ""};
        constexpr s_descriptor option_library{"library", "positional", "",
            "Path to the linked native game library.", ""};
        constexpr s_descriptor option_hot_expand_dir{"--hot-expand-dir", "directory", "",
            "Internal live cache-miss transport; requires a Python compiler supervisor.", ""};
        constexpr s_descriptor option_iop_rom0{"--iop-rom0", "file", "",
            "Boot a caller-supplied 4 MiB PS2 BIOS image.", ""};
        constexpr s_descriptor option_gs_field_probe{"--gs-field-probe", "output", "",
            "Write bounded GS field diagnostics as JSONL.", ""};

        constexpr s_direct_option boot_options[]{
            {"Session", &option_elf},
            {"Session", &option_work_dir},
            {"Session", &option_report},
            {"Session", &option_expansion_passes},
            {"Session", &option_expansion_per_pass},
            {"Session", &option_replay_after_expand},
            {"Session", &option_live_full_relink},
            {"Session", &option_no_recompile},
            {"Session", &option_quick_probe},
            {"Session", &option_ll_progress},
            {"Session", &option_driver},
            {"Display", &option_gs_snapshot},
            {"Display", &option_gs_upload_snapshot},
            {"Display", &option_gs_webgpu_snapshot},
            {"Display", &option_speed_percent},
            {"Display", &option_gs_webgpu_window},
            {"Disc and IOP", &option_disc_folder},
            {"Disc and IOP", &option_disc_image},
            {"Disc and IOP", &option_iop_irx},
            {"Disc and IOP", &option_iop_start_all},
            {"Disc and IOP", &option_iop_quantum},
            {"Disc and IOP", &option_disc_root},
            {"Disc and IOP", &option_no_iop_catalog},
            {"Disc and IOP", &option_iop_auto_irx},
            {"Disc and IOP", &option_iop_irx_list},
            {"Runtime", &option_max_dispatches},
            {"Runtime", &option_loop_budget},
            {"Runtime", &option_loop_yield_resumes},
            {"Runtime", &option_sif_poll_limit},
            {"Runtime", &option_entry},
            {"Runtime", &option_stack},
            {"Runtime", &option_ee_clock},
            {"Runtime", &option_kseg_ram},
            {"Runtime", &option_hle_startup},
            {"Runtime", &option_memcard_discard_writes},
            {"Runtime", &option_kernel_ram},
            {"Runtime", &option_max_expansion_dispatches},
            {"Runtime", &option_max_replay_dispatches},
            {"Runtime", &option_timeout_seconds},
            {"Translation", &option_build_dir},
            {"Translation", &option_config},
            {"Translation", &option_functions},
            {"Translation", &option_extra_functions},
            {"Translation", &option_auto_expand_table},
            {"Translation", &option_pdb},
            {"Translation", &option_emit_opt},
            {"Translation", &option_emit_jobs},
            {"Translation", &option_relink_existing},
            {"Trace", &option_trace_instructions},
            {"Trace", &option_trace_instructions_window},
            {"Trace", &option_trace_entry},
            {"Trace", &option_watch_word},
            {"Trace", &option_trace_v0},
            {"Trace", &option_trace_store},
        };

        constexpr s_direct_option game_options[]{
            {"Inputs", &option_elf},
            {"Inputs", &option_work_dir_required},
            {"Inputs", &option_report_required},
            {"Inputs", &option_timeout_seconds},
            {"Translation", &option_build_dir},
            {"Translation", &option_config},
            {"Translation", &option_functions},
            {"Translation", &option_extra_functions},
            {"Translation", &option_auto_expand},
            {"Translation", &option_replay_after_expand_required},
            {"Translation", &option_live_full_relink_required},
            {"Translation", &option_auto_expand_table},
            {"Translation", &option_pdb},
            {"Translation", &option_emit_opt},
            {"Translation", &option_emit_jobs},
            {"Translation", &option_no_recompile},
            {"Translation", &option_relink_existing},
            {"Translation", &option_link_only},
            {"Runtime", &option_max_dispatches},
            {"Runtime", &option_loop_budget},
            {"Runtime", &option_loop_yield_resumes},
            {"Runtime", &option_sif_poll_limit},
            {"Runtime", &option_entry},
            {"Runtime", &option_stack},
            {"Runtime", &option_ee_clock},
            {"Runtime", &option_kseg_ram},
            {"Runtime", &option_hle_startup},
            {"Runtime", &option_memcard_discard_writes},
            {"Runtime", &option_kernel_ram},
            {"Disc and IOP", &option_disc_folder},
            {"Disc and IOP", &option_disc_image},
            {"Disc and IOP", &option_iop_irx},
            {"Disc and IOP", &option_iop_start_all},
            {"Disc and IOP", &option_iop_quantum},
            {"Disc and IOP", &option_iop_irx_list},
            {"Display", &option_gs_snapshot},
            {"Display", &option_gs_upload_snapshot},
            {"Display", &option_gs_webgpu_snapshot},
            {"Display", &option_speed_percent},
            {"Display", &option_gs_webgpu_window},
            {"Trace", &option_trace},
            {"Trace", &option_trace_instructions},
            {"Trace", &option_trace_instructions_window},
            {"Trace", &option_trace_entry},
            {"Trace", &option_watch_word},
            {"Trace", &option_trace_v0},
            {"Trace", &option_trace_store},
        };

        constexpr s_direct_option runner_options[]{
            {"Inputs", &option_elf},
            {"Inputs", &option_library},
            {"Inputs", &option_report_required},
            {"Runtime", &option_max_dispatches},
            {"Runtime", &option_loop_budget},
            {"Runtime", &option_loop_yield_resumes},
            {"Runtime", &option_sif_poll_limit},
            {"Runtime", &option_entry},
            {"Runtime", &option_stack},
            {"Runtime", &option_ee_clock},
            {"Runtime", &option_kseg_ram},
            {"Runtime", &option_hle_startup},
            {"Runtime", &option_memcard_discard_writes},
            {"Runtime", &option_kernel_ram},
            {"Runtime", &option_hot_expand_dir},
            {"Disc and IOP", &option_disc_folder},
            {"Disc and IOP", &option_disc_image},
            {"Disc and IOP", &option_iop_irx},
            {"Disc and IOP", &option_iop_start_all},
            {"Disc and IOP", &option_iop_quantum},
            {"Disc and IOP", &option_iop_rom0},
            {"Display", &option_gs_snapshot},
            {"Display", &option_gs_upload_snapshot},
            {"Display", &option_gs_webgpu_snapshot},
            {"Display", &option_speed_percent},
            {"Display", &option_gs_webgpu_window},
            {"Display", &option_gs_field_probe},
            {"Trace", &option_trace},
            {"Trace", &option_trace_instructions},
            {"Trace", &option_trace_instructions_window},
            {"Trace", &option_trace_entry},
            {"Trace", &option_watch_word},
            {"Trace", &option_trace_v0},
            {"Trace", &option_trace_store},
        };

        constexpr std::string_view tools[]{"Boot session", "Game runner (Python)", "Native runner"};

        std::span<const s_direct_option> options_for(std::string_view tool)
        {
            if (tool == tools[0])
            {
                return boot_options;
            }
            if (tool == tools[1])
            {
                return game_options;
            }
            if (tool == tools[2])
            {
                return runner_options;
            }
            throw std::runtime_error("unknown Direct tool");
        }

        std::string path_text(std::filesystem::path path)
        {
            const auto value = path.make_preferred().u8string();
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }

        std::filesystem::path from_text(const std::string& value)
        {
            return std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(value.data()), value.size()));
        }

        // Match Python str.splitlines for UTF-8 preferences, retaining literal
        // argument whitespace. Other control bytes are rejected on transport.
        std::size_t line_break(std::string_view text)
        {
            if (text.starts_with("\r\n"))
            {
                return 2;
            }
            if (!text.empty() && std::string_view("\r\n\v\f\x1c\x1d\x1e").find(text.front()) != text.npos)
            {
                return 1;
            }
            if (text.starts_with("\xc2\x85"))
            {
                return 2;
            }
            if (text.starts_with("\xe2\x80\xa8") || text.starts_with("\xe2\x80\xa9"))
            {
                return 3;
            }
            return 0;
        }

        bool blank(std::string_view text)
        {
            while (!text.empty())
            {
                const auto ch = static_cast<unsigned char>(text.front());
                if ((ch >= 9 && ch <= 13) || (ch >= 28 && ch <= 32))
                {
                    text.remove_prefix(1);
                }
                else if (text.starts_with("\xc2\x85") || text.starts_with("\xc2\xa0"))
                {
                    text.remove_prefix(2);
                }
                else if (text.starts_with("\xe1\x9a\x80") || text.starts_with("\xe2\x80\xa8") ||
                         text.starts_with("\xe2\x80\xa9") || text.starts_with("\xe2\x80\xaf") ||
                         text.starts_with("\xe2\x81\x9f") || text.starts_with("\xe3\x80\x80") ||
                         (text.size() >= 3 && text.starts_with("\xe2\x80") &&
                          static_cast<unsigned char>(text[2]) >= 0x80 &&
                          static_cast<unsigned char>(text[2]) <= 0x8a))
                {
                    text.remove_prefix(3);
                }
                else
                {
                    return false;
                }
            }
            return true;
        }

        std::vector<std::string> lines(std::string_view text)
        {
            std::vector<std::string> result;
            std::size_t start = 0;
            for (std::size_t i = 0; i < text.size();)
            {
                const auto length = line_break(text.substr(i));
                if (length != 0)
                {
                    const auto item = text.substr(start, i - start);
                    if (!blank(item))
                    {
                        result.emplace_back(item);
                    }
                    i += length;
                    start = i;
                }
                else
                {
                    ++i;
                }
            }
            if (!blank(text.substr(start)))
            {
                result.emplace_back(text.substr(start));
            }
            return result;
        }

        std::string packed_field(std::string_view text)
        {
            return std::to_string(text.size()) + ":" + std::string(text);
        }

        void validate_argument(std::string_view text)
        {
            if (std::any_of(text.begin(), text.end(),
                [](unsigned char ch) { return ch < 32 || ch == 127; }))
            {
                throw std::runtime_error("Direct arguments must not contain control characters");
            }
        }

        std::string transport(std::span<const std::string> arguments)
        {
            constexpr char hex[] = "0123456789abcdef";
            std::string result = "MIPS_DIRECT_ARGV_V1\n";
            for (const auto& arg : arguments)
            {
                validate_argument(arg);
                for (unsigned char ch : arg)
                {
                    result.push_back(hex[ch >> 4]);
                    result.push_back(hex[ch & 15]);
                }
                result.push_back('\n');
            }
            return result + "END\n";
        }

        std::filesystem::path input_path(const std::filesystem::path& workspace, std::string_view text)
        {
            if (text.empty())
            {
                throw std::runtime_error("empty Direct input path");
            }
            return std::filesystem::canonical(workspace / expand_current_user_path(text));
        }

        std::filesystem::path output_path(const std::filesystem::path& workspace, std::string_view text)
        {
            if (text.empty())
            {
                throw std::runtime_error("empty Direct output path");
            }
            return std::filesystem::weakly_canonical(workspace / expand_current_user_path(text));
        }

        std::string_view diagnostic_leaf(std::string_view name)
        {
            constexpr std::pair<std::string_view, std::string_view> leaves[]{
                {"--report", "runner-report.json"},
                {"--trace-instructions", "instructions.log"},
                {"--gs-snapshot", "gs-display.ppm"},
                {"--gs-upload-snapshot", "gs-upload.ppm"},
                {"--gs-webgpu-snapshot", "gs-webgpu.ppm"},
                {"--report.performance.csv", "runner-report.json.performance.csv"},
                {"--report.pc-profile.csv", "runner-report.json.pc-profile.csv"},
                {"--gs-webgpu-snapshot.display", "gs-webgpu-display.ppm"}};
            for (const auto& [key, leaf] : leaves)
            {
                if (key == name)
                {
                    return leaf;
                }
            }
            return {};
        }

        bool reserved_diagnostic(std::string_view name, const std::filesystem::path& path,
                                 const std::filesystem::path& runtime)
        {
            if (path.parent_path() != runtime)
            {
                return false;
            }
            const auto file = path_text(path.filename());
            if (name == "--report")
            {
                return file == "first-boot.json" || file == "quick-probe.json";
            }
            if (name == "--report.performance.csv" || name == "--report.pc-profile.csv")
            {
                const std::string suffix(name.substr(8));
                return file == "first-boot.json" + suffix || file == "quick-probe.json" + suffix;
            }
            return (name == "--gs-snapshot" && file == "gs-display.ppm") ||
                (name == "--gs-upload-snapshot" && file == "gs-upload.ppm") ||
                (name == "--gs-webgpu-snapshot" && file == "gs-webgpu.ppm") ||
                (name == "--gs-webgpu-snapshot.display" && file == "gs-webgpu-display.ppm");
        }

        t_json output_identity(const std::filesystem::path& path)
        {
            if (std::filesystem::weakly_canonical(path) != path ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(path)))
            {
                throw std::runtime_error("redirected Direct diagnostic output");
            }
            if (!std::filesystem::exists(path))
            {
                return nullptr;
            }
            const auto digest = digest_regular_file(path);
            return t_json{{"sha256", digest.sha256}, {"size", digest.size}};
        }

        std::uint32_t bounded_number(std::string_view text, std::uint32_t minimum,
                                     std::uint32_t maximum, std::string_view option)
        {
            std::uint32_t value{};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
            if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
                value < minimum || value > maximum)
            {
                throw std::runtime_error("invalid Direct numeric option: " + std::string(option));
            }
            return value;
        }

        std::string_view trim_ascii(std::string_view value)
        {
            const auto first = value.find_first_not_of(" \t\r\n\v\f");
            return first == value.npos ? std::string_view{} :
                value.substr(first, value.find_last_not_of(" \t\r\n\v\f") - first + 1);
        }

        std::vector<std::filesystem::path> read_irx_list(const std::filesystem::path& file)
        {
            const auto digest = digest_regular_file(file);
            if (digest.size > 1024u * 1024u)
            {
                throw std::runtime_error("IOP IRX list exceeds 1 MiB");
            }
            std::ifstream stream(file, std::ios::binary);
            std::string raw(static_cast<std::size_t>(digest.size), '\0');
            stream.read(raw.data(), static_cast<std::streamsize>(raw.size()));
            if (!stream || stream.peek() != std::char_traits<char>::eof() ||
                digest_regular_file(file).sha256 != digest.sha256)
            {
                throw std::runtime_error("IOP IRX list changed or could not be read");
            }
            // Validate UTF-8 even in comments; accept the historical UTF-8 BOM.
            (void)t_json(raw).dump();
            if (raw.starts_with("\xef\xbb\xbf"))
            {
                raw.erase(0, 3);
            }
            std::vector<std::filesystem::path> result;
            for (const auto& line : lines(raw))
            {
                const auto value = trim_ascii(line);
                if (value.empty() || value.starts_with("#"))
                {
                    continue;
                }
                validate_argument(value);
                if (result.size() == 32u)
                {
                    throw std::runtime_error("maximum 32 IOP IRX modules");
                }
                const auto path = input_path(file.parent_path(), value);
                (void)digest_regular_file(path);
                result.push_back(path);
            }
            if (result.empty())
            {
                throw std::runtime_error("IOP IRX list contains no module paths");
            }
            return result;
        }

        struct s_preparation_arguments
        {
            std::string elf;
            std::map<std::string, std::vector<std::string>> values;
            std::set<std::string> flags;
        };

        s_preparation_arguments parse_preparation_arguments(std::string_view tool,
            std::span<const std::string> arguments)
        {
            if (tool != tools[0] && tool != tools[1])
            {
                throw std::runtime_error("expected Boot session or Game runner");
            }
            const auto descriptors = options_for(tool);
            s_preparation_arguments result;
            std::size_t packed_size{};
            if (arguments.size() > 256u)
            {
                throw std::runtime_error("Direct argument count exceeds limit");
            }
            for (std::size_t i = 0; i < arguments.size(); ++i)
            {
                const auto& arg = arguments[i];
                validate_argument(arg);
                packed_size += packed_field(arg).size();
                if (packed_size > 8192u)
                {
                    throw std::runtime_error("Direct argument transport exceeds limit");
                }
                if (!arg.starts_with("--"))
                {
                    if (!result.elf.empty() || arg.empty() || arg.starts_with("-"))
                    {
                        throw std::runtime_error("expected exactly one Direct ELF positional");
                    }
                    result.elf = arg;
                    continue;
                }
                const auto equals = arg.find('=');
                const auto name = arg.substr(0, equals);
                const auto found = std::find_if(descriptors.begin(), descriptors.end(),
                    [&](const auto& option) { return option.descriptor->name == name; });
                if (found == descriptors.end())
                {
                    throw std::runtime_error("unsupported Direct preparation option: " + name);
                }
                const auto kind = found->descriptor->kind;
                if (kind == "flag")
                {
                    if (equals != arg.npos || !result.flags.insert(name).second)
                    {
                        throw std::runtime_error("invalid or duplicate Direct flag: " + name);
                    }
                    continue;
                }
                std::string value;
                if (equals != arg.npos)
                {
                    value = arg.substr(equals + 1);
                }
                else
                {
                    if (++i >= arguments.size() || arguments[i].starts_with("--"))
                    {
                        throw std::runtime_error("missing Direct option value: " + name);
                    }
                    value = arguments[i];
                    validate_argument(value);
                    packed_size += packed_field(value).size();
                    if (packed_size > 8192u)
                    {
                        throw std::runtime_error("Direct argument transport exceeds limit");
                    }
                }
                auto& row = result.values[name];
                if ((!row.empty() && kind != "repeat") || value.empty())
                {
                    throw std::runtime_error("empty or duplicate Direct option: " + name);
                }
                row.push_back(std::move(value));
            }
            if (result.elf.empty())
            {
                throw std::runtime_error("Direct preparation requires an ELF");
            }
            return result;
        }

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

        t_json defaults_for(const std::filesystem::path& workspace,
                            const std::filesystem::path& raw_disc, std::string_view tool)
        {
            options_for(tool);
            const auto disc = expand_current_user_path(path_text(raw_disc));
            auto work = std::filesystem::path("generated") / "<ELF_ID>" / "ee";
            auto session = std::filesystem::path("runtime") / "<ELF_ID>";
            std::filesystem::path elf;
            try
            {
                elf = resolve_boot_elf(workspace / disc);
                const auto layout = inspect_game_layout(workspace, elf);
                work = layout.ee;
                session = layout.runtime;
            }
            catch (const std::exception&)
            {
                // Preserve legacy placeholder defaults when no title is available.
            }
            t_json values{
                {"--disc-folder", path_text(disc.empty() ? std::filesystem::path(".") : disc)},
                {"--report", path_text(session / "first-boot.json")},
                {"--gs-snapshot", path_text(session / "gs-display.ppm")},
                {"--gs-upload-snapshot", path_text(session / "gs-upload.ppm")},
                {"--gs-webgpu-snapshot", path_text(session / "gs-webgpu.ppm")},
                {"--gs-webgpu-window", true}, {"--max-dispatches", "6000000"},
                {"--loop-budget", "1000000"}, {"--loop-yield-resumes", "16"},
                {"--sif-poll-limit", "2048"}, {"--hle-startup", true}, {"--kseg-ram", true}};
            if (!elf.empty())
            {
                values["elf"] = path_text(elf);
            }
            if (tool == tools[2])
            {
                values["library"] = path_text(work / "game-translated.dll");
                values["--trace"] = true;
            }
            else
            {
                const auto jobs = std::thread::hardware_concurrency();
                values.update(t_json{{"--build-dir", "build"}, {"--config", "Release"},
                    {"--work-dir", path_text(work)}, {"--emit-jobs", std::to_string(std::min(32u, jobs ? jobs : 8u))},
                    {"--emit-opt", "0"}, {"--functions", "all"}, {"--timeout-seconds", "600"}});
                if (tool == tools[0])
                {
                    values.update(t_json{{"--disc-root", path_text(disc.empty() ? std::filesystem::path(".") : disc)},
                        {"--expansion-passes", "8"}, {"--expansion-per-pass", "128"}, {"--ll-progress", true}});
                }
                else
                {
                    values.update(t_json{{"--auto-expand", "128"}, {"--trace", true}});
                }
            }
            return values;
        }

        std::vector<std::string> arguments_for(std::string_view tool, const t_json& values,
                                               std::string_view extra)
        {
            const auto legacy = lines(extra);
            std::vector<std::string> args;
            for (const auto& option : options_for(tool))
            {
                const auto& desc = *option.descriptor;
                const std::string name(desc.name);
                const auto found = values.find(name);
                if (desc.kind == "flag")
                {
                    if (found != values.end() && found->is_boolean() && json_boolean(*found))
                    {
                        args.push_back(name);
                    }
                    continue;
                }
                const auto value = found != values.end() && found->is_string() ?
                    std::string_view(json_text(*found)) : desc.initial;
                if (blank(value))
                {
                    if ((desc.kind == "positional" || desc.kind == "required-directory" ||
                         desc.kind == "required-output") && legacy.empty())
                    {
                        throw std::runtime_error(name + " is required for Direct tool");
                    }
                    continue;
                }
                if (desc.kind == "positional")
                {
                    args.emplace_back(value);
                }
                else if (desc.kind == "repeat")
                {
                    for (const auto& item : lines(value))
                    {
                        args.push_back(name + "=" + item);
                    }
                }
                else
                {
                    args.push_back(name + "=" + std::string(value));
                }
            }
            args.insert(args.end(), legacy.begin(), legacy.end());
            for (const auto& arg : args)
            {
                validate_argument(arg);
            }
            return args;
        }
    }

    t_json direct_preparation_plan(const std::filesystem::path& workspace, std::string_view tool,
                                  std::span<const std::string> arguments)
    {
        const auto parsed = parse_preparation_arguments(tool, arguments);
        const bool boot = tool == tools[0];
        const auto root = std::filesystem::canonical(workspace);
        const auto value = [&](const char* name, const char* fallback = "")
        {
            const auto found = parsed.values.find(name);
            return found == parsed.values.end() ? std::string(fallback) : found->second.front();
        };
        const auto flag = [&](const char* name) { return parsed.flags.contains(name); };
        const auto number = [&](const char* name, const char* fallback, std::uint32_t min, std::uint32_t max)
        {
            return bounded_number(value(name, fallback), min, max, name);
        };
        const auto elf = input_path(root, parsed.elf);
        (void)digest_regular_file(elf);
        const auto disc_raw = value("--disc-folder");
        if (disc_raw.empty() || !value("--disc-image").empty())
        {
            throw std::runtime_error("native Direct preparation currently requires an extracted disc folder");
        }
        const auto disc = input_path(root, disc_raw);
        if (resolve_boot_elf(disc) != elf)
        {
            throw std::runtime_error("Direct ELF is not the selected disc BOOT2");
        }
        const auto layout = inspect_game_layout(root, elf);
        const auto work_raw = value("--work-dir");
        if (!work_raw.empty() && output_path(root, work_raw) != layout.ee)
        {
            throw std::runtime_error("native Direct preparation requires the canonical EE work directory");
        }
        const auto build = output_path(root, value("--build-dir", "build"));
        const auto configuration = value("--config", "Release");
        if (configuration != "Release" && configuration != "Debug" &&
            configuration != "RelWithDebInfo" && configuration != "MinSizeRel")
        {
            throw std::runtime_error("invalid Direct build configuration");
        }
        const auto functions = value("--functions", "entry");
        if (functions != "all")
        {
            throw std::runtime_error("native Direct preparation currently requires --functions=all");
        }
        if (flag("--replay-after-expand") || flag("--live-full-relink") || flag("--pdb") ||
            !value("--extra-functions").empty() || !value("--driver").empty())
        {
            throw std::runtime_error("unsupported native Direct compilation or expansion mode");
        }
        const bool reuse = flag("--no-recompile");
        const bool relink = flag("--relink-existing");
        const bool link_only = flag("--link-only");
        if (reuse && relink)
        {
            throw std::runtime_error("no-recompile and relink-existing are mutually exclusive");
        }
        const auto profile = number("--emit-opt", "0", 0, 5);
        const auto workers = number("--emit-jobs", "2", 1, 32);
        const auto seconds = number("--timeout-seconds", "10", 1, 3600);
        const auto dispatches = number("--max-dispatches", "10000", 1,
            std::numeric_limits<std::uint32_t>::max());
        const auto expansion_dispatches = boot && parsed.values.contains("--max-expansion-dispatches") ?
            number("--max-expansion-dispatches", "", 1, std::numeric_limits<std::uint32_t>::max()) : dispatches;
        const auto replay_dispatches = boot && parsed.values.contains("--max-replay-dispatches") ?
            number("--max-replay-dispatches", "", 1, std::numeric_limits<std::uint32_t>::max()) : dispatches;
        const auto expansion_passes = boot ? number("--expansion-passes", "2", 1, 64) : 0u;
        const auto miss_budget = boot ? number("--expansion-per-pass", "128", 1, 128) :
            number("--auto-expand", "0", 0, 128);
        const auto table_budget = number("--auto-expand-table", "24", 0, 128);
        if (link_only && miss_budget != 0)
        {
            throw std::runtime_error("link-only cannot expand guest functions");
        }
        const auto loop = number("--loop-budget", "0", 0, std::numeric_limits<std::uint32_t>::max());
        const auto yields = number("--loop-yield-resumes", "0", 0, std::numeric_limits<std::uint32_t>::max());
        const auto sif = number("--sif-poll-limit", "0", 0, std::numeric_limits<std::uint32_t>::max());
        if (yields != 0 && loop == 0)
        {
            throw std::runtime_error("loop-yield-resumes requires a positive loop budget");
        }
        const auto clock = value("--ee-clock", "reference-compat");
        if (clock != "reference-compat" && clock != "off")
        {
            throw std::runtime_error("invalid Direct EE clock");
        }
        const bool window = flag("--gs-webgpu-window");
        const bool quick = flag("--quick-probe");
        const bool snapshots = parsed.values.contains("--gs-snapshot") ||
            parsed.values.contains("--gs-upload-snapshot") || parsed.values.contains("--gs-webgpu-snapshot");
        if (quick && (window || snapshots))
        {
            throw std::runtime_error("Quick probe cannot produce graphical output");
        }
        if (boot && !value("--disc-root").empty() && input_path(root, value("--disc-root")) != disc)
        {
            throw std::runtime_error("native Direct catalog root must match the disc folder");
        }
        const auto automatic_irx = parsed.values.find("--iop-auto-irx");
        const bool catalogue_enabled = boot && !flag("--no-iop-catalog");
        if (automatic_irx != parsed.values.end() && (!catalogue_enabled ||
            parsed.values.contains("--iop-irx") || parsed.values.contains("--iop-irx-list")))
        {
            throw std::runtime_error("automatic IRX selection requires catalogue discovery and no manual IRX list");
        }
        t_json catalogue = nullptr;
        std::string catalogue_error;
        if (catalogue_enabled)
        {
            try
            {
                catalogue = inspect_iop_catalogue(elf, disc);
            }
            catch (const std::exception& error)
            {
                // Diagnostic discovery alone must not prevent boot. An
                // explicit bootstrap request, however, requires resolution.
                if (automatic_irx != parsed.values.end())
                {
                    throw;
                }
                catalogue_error = error.what();
            }
        }
        std::vector<std::filesystem::path> irx;
        const auto list = value("--iop-irx-list");
        const auto explicit_irx = parsed.values.find("--iop-irx");
        if (!list.empty())
        {
            if (explicit_irx != parsed.values.end())
            {
                throw std::runtime_error("explicit IRX and IRX list are mutually exclusive");
            }
            irx = read_irx_list(input_path(root, list));
        }
        else if (explicit_irx != parsed.values.end())
        {
            if (explicit_irx->second.size() > 32u)
            {
                throw std::runtime_error("maximum 32 IOP IRX modules");
            }
            for (const auto& item : explicit_irx->second)
            {
                const auto path = input_path(root, item);
                (void)digest_regular_file(path);
                irx.push_back(path);
            }
        }
        if (automatic_irx != parsed.values.end())
        {
            for (const auto& item : select_iop_bootstrap(catalogue, automatic_irx->second))
            {
                const auto path = from_text(json_text(item));
                (void)digest_regular_file(path);
                irx.push_back(path);
            }
        }
        const auto quantum = number("--iop-quantum", "256", 1, 65536);
        if (flag("--iop-start-all") && irx.empty())
        {
            throw std::runtime_error("IOP start-all requires IRX modules");
        }
        std::vector<std::string> common{"--loop-budget=" + std::to_string(loop),
            "--loop-yield-resumes=" + std::to_string(yields), "--ee-clock=" + clock,
            "--sif-poll-limit=" + std::to_string(sif), "--disc-folder=" + path_text(disc)};
        for (const auto& item : irx)
        {
            common.push_back("--iop-irx=" + path_text(item));
        }
        if (!irx.empty())
        {
            common.push_back("--iop-quantum=" + std::to_string(quantum));
            if (flag("--iop-start-all"))
            {
                common.emplace_back("--iop-start-all");
            }
        }
        for (const char* name : {"--hle-startup", "--kseg-ram"})
        {
            if (flag(name))
            {
                common.emplace_back(name);
            }
        }
        for (const char* name : {"--entry", "--stack", "--trace-entry", "--watch-word",
                                 "--trace-v0", "--trace-store", "--trace-instructions-window"})
        {
            if (parsed.values.contains(name))
            {
                // The underlying native runner retains address and interval
                // validation. Do not reinterpret literal guest addresses.
                common.push_back(std::string(name) + "=" + value(name));
            }
        }
        if (parsed.values.contains("--trace-instructions-window") &&
            !parsed.values.contains("--trace-instructions"))
        {
            throw std::runtime_error("instruction window requires an instruction trace");
        }
        if (parsed.values.contains("--kernel-ram"))
        {
            if (!flag("--kseg-ram"))
            {
                throw std::runtime_error("kernel RAM requires KSEG RAM");
            }
            const auto path = input_path(root, value("--kernel-ram"));
            if (digest_regular_file(path).size != 0x80000u)
            {
                throw std::runtime_error("kernel RAM must be exactly 512 KiB");
            }
            std::ifstream stream(path, std::ios::binary);
            char signature[4]{};
            if (!stream.read(signature, sizeof(signature)) ||
                (signature[0] == 'P' && signature[1] == 'K' &&
                 ((signature[2] == 3 && signature[3] == 4) ||
                  (signature[2] == 5 && signature[3] == 6) ||
                  (signature[2] == 7 && signature[3] == 8))))
            {
                throw std::runtime_error("kernel RAM must be raw bytes, not a ZIP archive");
            }
            common.push_back("--kernel-ram=" + path_text(path));
        }
        t_json outputs = t_json::object();
        std::set<std::filesystem::path> output_files;
        const auto append_output = [&](const char* name, const std::string& raw)
        {
            const auto path = (root / expand_current_user_path(raw)).lexically_normal();
            if (raw.empty() || std::filesystem::weakly_canonical(path) != path ||
                std::filesystem::is_symlink(std::filesystem::symlink_status(path)))
            {
                throw std::runtime_error("redirected or empty Direct diagnostic output");
            }
            // Preparation plans never permit diagnostic output into generated
            // guest caches. Execution must revalidate before opening anything.
            const auto relative = path.lexically_relative(root / "generated");
            if (path == elf || path == disc || path == root ||
                (!relative.empty() && *relative.begin() != "..") ||
                !output_files.insert(path).second ||
                std::filesystem::is_directory(path))
            {
                throw std::runtime_error("unsafe or overlapping Direct output");
            }
            outputs[name] = path_text(path);
        };
        for (const char* name : {"--report", "--trace-instructions", "--gs-snapshot",
                                 "--gs-upload-snapshot", "--gs-webgpu-snapshot"})
        {
            if (parsed.values.contains(name))
            {
                append_output(name, value(name));
            }
        }
        if (boot && !outputs.contains("--report"))
        {
            append_output("--report", path_text(layout.runtime / (quick ? "quick-probe.json" : "first-boot.json")));
        }
        const auto final_budget = boot ?
            (window || parsed.values.contains("--gs-webgpu-snapshot") ? miss_budget : 0u) : miss_budget;
        auto final_args = common;
        final_args.insert(final_args.begin(), "--max-dispatches=" + std::to_string(replay_dispatches));
        if (boot || flag("--trace"))
        {
            final_args.emplace_back("--trace");
        }
        if (flag("--memcard-discard-writes") || final_budget != 0)
        {
            final_args.emplace_back("--memcard-discard-writes");
        }
        for (const char* name : {"--trace-instructions", "--report", "--gs-snapshot",
                                 "--gs-upload-snapshot", "--gs-webgpu-snapshot"})
        {
            if (outputs.contains(name))
            {
                final_args.push_back(std::string(name) + "=" + json_text(outputs.at(name)));
            }
        }
        if (window)
        {
            final_args.emplace_back("--gs-webgpu-window");
            if (parsed.values.contains("--speed-percent"))
            {
                final_args.push_back("--speed-percent=" +
                    std::to_string(number("--speed-percent", "", 0, 1000)));
            }
        }
        auto expansion_args = common;
        expansion_args.insert(expansion_args.begin(), "--max-dispatches=" + std::to_string(expansion_dispatches));
        if (boot)
        {
            expansion_args.emplace_back("--memcard-discard-writes");
            for (const char* name : {"--trace-instructions", "--report"})
            {
                if (outputs.contains(name))
                {
                    expansion_args.push_back(std::string(name) + "=" + json_text(outputs.at(name)));
                }
            }
        }
        t_json pending = t_json::array();
        return t_json{{"schema", "ps2-native-direct-preparation-plan-v1"}, {"tool", tool},
            {"workspace", path_text(root)}, {"elf", path_text(elf)}, {"disc", path_text(disc)},
            {"work", path_text(layout.ee)}, {"build", path_text(build)}, {"configuration", configuration},
            {"profile", profile}, {"workers", workers}, {"timeout_ms", seconds * 1000u},
            {"max_dispatches", replay_dispatches}, {"expansion_dispatches", expansion_dispatches},
            {"no_recompile", reuse}, {"relink_existing", relink}, {"link_only", link_only},
            {"quick_probe", quick}, {"expansion_passes", expansion_passes}, {"miss_budget", miss_budget},
            {"final_miss_budget", final_budget}, {"auto_expand_table", table_budget},
            {"expansion_arguments", boot ? t_json(expansion_args) : t_json::array()},
            {"final_arguments", quick || link_only ? t_json::array() : t_json(final_args)},
            {"outputs", outputs}, {"pending", pending}, {"runtime_launch_allowed", false},
            {"iop_catalogue_enabled", catalogue_enabled}, {"iop_catalogue", catalogue},
            {"iop_catalogue_error", catalogue_error}};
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

    std::string direct_preparation_help(std::string_view tool)
    {
        if (tool != tools[0] && tool != tools[1])
        {
            throw std::runtime_error("unknown native Direct preparation tool");
        }
        std::string result = tool == tools[0] ? "Native C++23 Direct Boot session\n" :
            "Native C++23 Direct Game runner\n";
        result += "Requires extracted BOOT2, canonical EE work, --functions=all, LLVM SDK and native tools.\n"
            "Existing-only reuse requires authenticated native cache. Custom driver, entry-only lifts,\n"
            "PDB, replay-after-expand and live-full-relink are not supported.\n"
            "Discovery budgets are bounded to 128 new functions per pass.\n\n";
        for (const auto& option : options_for(tool))
        {
            const auto& desc = *option.descriptor;
            result += std::string(desc.name) + "  " + std::string(desc.help) + "\n";
        }
        return result;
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

    t_json publish_direct_preparation_outputs(const t_json& plan,
                                       const std::filesystem::path& session)
    {
        // Prior identities were captured before execution. Only cooperating
        // native publishers are serialized; legacy clients do not take this lock.
        const auto runtime = from_text(json_text(plan.at("diagnostic_runtime")));
        const c_file_lock lock(runtime / ".native-direct-outputs.lock");
        auto published = t_json::object();
        for (const auto& [name, leaf] : json_object(plan.at("staged_outputs")))
        {
            const auto& file = json_text(leaf);
            if (diagnostic_leaf(name).empty() || file != diagnostic_leaf(name))
            {
                throw std::runtime_error("invalid Direct staged output");
            }
            const auto from = session / from_text(file);
            const auto to = from_text(json_text(plan.at("diagnostic_targets").at(name)));
            const auto& previous = plan.at("diagnostic_previous").at(name);
            if (output_identity(to) != previous ||
                (!previous.is_null() && !reserved_diagnostic(name, to, runtime)))
            {
                throw std::runtime_error("Direct output destination changed");
            }
            const auto incoming = output_identity(from);
            if (incoming.is_null() && previous.is_null())
            {
                continue;
            }
            t_json entry{{"path", path_text(to)}, {"sha256", incoming.is_null() ?
                t_json(nullptr) : incoming.at("sha256")}};
            if (!previous.is_null())
            {
                const auto backup = session / from_text("previous-" + file);
                if (!std::filesystem::copy_file(to, backup) ||
                    output_identity(backup) != previous || output_identity(to) != previous)
                {
                    throw std::runtime_error("Direct previous output preservation failed");
                }
                entry["previous_sha256"] = previous.at("sha256");
                entry["previous_file"] = path_text(backup.filename());
            }
            if (incoming.is_null())
            {
                if (output_identity(to) != previous || !std::filesystem::remove(to))
                {
                    throw std::runtime_error("Direct stale output retirement failed");
                }
                entry["retired"] = true;
                published[name] = std::move(entry);
                continue;
            }
            std::filesystem::create_directories(to.parent_path());
            if (std::filesystem::canonical(to.parent_path()) != to.parent_path())
            {
                throw std::runtime_error("redirected Direct diagnostic parent");
            }
            // Stage on the destination filesystem, not the session filesystem.
            const auto stage = to.parent_path() / (".native-direct-stage-" + file);
            if (!std::filesystem::create_directory(stage))
            {
                throw std::runtime_error("Direct diagnostic staging exists");
            }
            const auto pending = stage / "output";
            try
            {
                if (!std::filesystem::copy_file(from, pending) ||
                    output_identity(pending) != incoming || output_identity(from) != incoming ||
                    output_identity(to) != previous)
                {
                    throw std::runtime_error("Direct diagnostic staging differs");
                }
                if (previous.is_null())
                {
                    std::filesystem::create_hard_link(pending, to);
                }
                else
                {
#ifdef _WIN32
                    if (!MoveFileExW(pending.c_str(), to.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                    {
                        throw std::runtime_error("Direct diagnostic replacement failed");
                    }
#else
                    std::filesystem::rename(pending, to);
#endif
                }
                if (output_identity(to) != incoming)
                {
                    throw std::runtime_error("Direct output publication differs");
                }
            }
            catch (...)
            {
                std::error_code ignored;
                std::filesystem::remove(pending, ignored);
                std::filesystem::remove(stage, ignored);
                throw;
            }
            std::error_code ignored;
            std::filesystem::remove(pending, ignored);
            std::filesystem::remove(stage, ignored);
            published[name] = std::move(entry);
        }
        return published;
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

    std::string direct_options_transport(std::string_view tool)
    {
        std::vector<std::string> records{"MIPS_DIRECT_OPTIONS_V1"};
        for (const auto& option : options_for(tool))
        {
            const auto& desc = *option.descriptor;
            records.push_back(packed_field(option.group) + packed_field(desc.name) + packed_field(desc.kind) +
                packed_field(desc.initial) + packed_field(desc.help) + packed_field(desc.choices));
        }
        return transport(records);
    }

    std::string direct_defaults_transport(const std::filesystem::path& workspace,
                                          const std::filesystem::path& disc,
                                          std::string_view tool)
    {
        return transport(arguments_for(tool, defaults_for(workspace, disc, tool), ""));
    }

    void migrate_direct_settings(const t_json& saved, t_options& values,
                                 const std::filesystem::path& workspace)
    {
        const auto selected = saved.find("tool");
        const auto raw_tools = saved.find("tool_options");
        const auto extra = saved.find("arguments");
        for (std::size_t i = 0; i < std::size(tools); ++i)
        {
            if (selected != saved.end() && selected->is_string() && json_text(*selected) == tools[i])
            {
                values["direct_tool"] = std::to_string(i);
            }
        }
        if ((raw_tools == saved.end() || !raw_tools->is_object() || raw_tools->empty()) &&
            (extra == saved.end() || !extra->is_string()))
        {
            return;
        }
        try
        {
            const auto disc = from_text(values.contains("disc") ? values.at("disc") : "PS2_GAME");
            for (std::size_t i = 0; i < std::size(tools); ++i)
            {
                const std::string tool(tools[i]);
                t_json raw;
                if (raw_tools != saved.end() && raw_tools->is_object() && raw_tools->contains(tool))
                {
                    raw = raw_tools->at(tool);
                }
                auto options = defaults_for(workspace, disc, tool);
                if (!raw.is_object())
                {
                    if (selected == saved.end() || !selected->is_string() || json_text(*selected) != tool ||
                        extra == saved.end() || !extra->is_string() || blank(json_text(*extra)))
                    {
                        continue;
                    }
                    raw = t_json::object();
                    raw["extra"] = *extra;
                    // Old literal argv includes its own positional arguments.
                    for (const auto& option : options_for(tool))
                    {
                        const auto& desc = *option.descriptor;
                        raw[std::string(desc.name)] = desc.kind == "flag" ? t_json(false) : t_json("");
                    }
                }
                for (const auto& option : options_for(tool))
                {
                    const auto& desc = *option.descriptor;
                    const std::string name(desc.name);
                    const auto found = raw.find(name);
                    if (found != raw.end() && (desc.kind == "flag" ? found->is_boolean() : found->is_string()))
                    {
                        options[name] = *found;
                    }
                }
                const auto additional = raw.find("extra");
                const auto args = arguments_for(tool, options,
                    additional != raw.end() && additional->is_string() ? json_text(*additional) : "");
                std::string packed;
                for (const auto& arg : args)
                {
                    packed += packed_field(arg);
                }
                if (args.size() <= 256 && packed.size() <= 8192)
                {
                    values["direct_argv_" + std::to_string(i)] = packed;
                }
                else
                {
                    throw std::runtime_error("Direct settings exceed transport limits");
                }
            }
        }
        catch (const std::exception&)
        {
            values["migration_note"] = "Some saved Direct arguments could not be migrated.";
        }
    }
}
