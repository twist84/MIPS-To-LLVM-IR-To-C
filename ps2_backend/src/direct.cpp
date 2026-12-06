#include "ps2_backend/direct.h"
#include "ps2_backend/disc.h"
#include "ps2_backend/layout.h"
#include "ps2_backend/session.h"
#include "ps2_backend/process.h"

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
