#include "direct_detail.h"

#include <stdexcept>

namespace ps2_backend::direct_detail
{
    namespace
    {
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
    }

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
}
