#pragma once

#include "settings.h"

namespace launcher
{
    enum class e_runtime_option
    {
        toggle, text, directory, file, either, session, pad
    };

    struct s_runtime_option
    {
        const char* key;
        const char* label;
        const char* initial;
        e_runtime_option kind;
        int page;
        const char* help;
    };

    inline constexpr const char* session_modes[] = {"Full replay", "Automatic", "Quick probe", "Matched neutral/Cross", "Recover translation cache"};
    inline constexpr const char* pad_modes[] = {"Neutral", "Cross replay", "Custom", "Scripted"};

    inline constexpr s_runtime_option runtime_options[] = {
        {"session_mode", "Session mode", "Full replay", e_runtime_option::session, 0, "Choose full replay, automatic, quick probe, matched controller comparison or cache recovery."},
        {"pad_profile", "Controller input", "Neutral", e_runtime_option::pad, 0, "Choose neutral input, a Cross pulse, custom pulse or scripted input."},
        {"unpatched_orc", "Unpatched ORC JIT", "0", e_runtime_option::toggle, 0, "Use native ORC JIT for unpatched full replay; requires the game window, live resume and fast overlays."},
        {"window", "Game window", "1", e_runtime_option::toggle, 0, "Open the graphical game window during the final replay."},
        {"snapshot", "GS snapshots", "1", e_runtime_option::toggle, 0, "Write GS snapshot images during supported sessions."},
        {"accept_ir", "Accept new IR (recovery)", "0", e_runtime_option::toggle, 0, "Allow new IR during explicit translation cache recovery."},
        {"cache_miss_resume", "Live cache-miss resume", "1", e_runtime_option::toggle, 0, "Resume from a live cache miss rather than replaying from boot."},
        {"precompile_all", "Precompile all functions", "1", e_runtime_option::toggle, 0, "Precompile all discovered guest functions before replay."},
        {"fast_overlays", "Fast overlays", "1", e_runtime_option::toggle, 0, "Use fast incremental overlays rather than full relinking for live resume."},
        {"runtime_idle_skip", "Accelerate idle polling", "1", e_runtime_option::toggle, 0, "Accelerate supported idle polling loops."},
        {"numeric_ps2_pad0_cross_first_poll", "Cross first poll", "200", e_runtime_option::text, 0, "First controller poll of the custom Cross pulse; positive whole number."},
        {"numeric_ps2_pad0_cross_poll_count", "Cross poll count", "8", e_runtime_option::text, 0, "Number of polls to hold the custom Cross pulse; 1 to 120."},
        {"runtime_pad_script", "Pad script", "200:8:cross", e_runtime_option::text, 0, "Scripted input as FIRST:HOLD:BUTTON[+BUTTON], separated by commas."},
        {"numeric_max_expansion_dispatches", "Expansion dispatch limit", "4294967295", e_runtime_option::text, 0, "Maximum guest dispatches per expansion replay; 1 to 4294967295."},
        {"numeric_max_replay_dispatches", "Replay dispatch limit", "4294967295", e_runtime_option::text, 0, "Maximum guest dispatches for the final replay; 1 to 4294967295."},
        {"numeric_boot_timeout_seconds", "Timeout (seconds)", "86400", e_runtime_option::text, 0, "Maximum boot session timeout in seconds; positive whole number."},
        {"numeric_expansion_passes", "Expansion passes", "8", e_runtime_option::text, 0, "Maximum number of expansion passes; 1 to 64."},
        {"numeric_expansion_per_pass", "Functions per expansion", "128", e_runtime_option::text, 0, "Maximum new functions per expansion pass; 1 to 1024."},
        {"numeric_emit_jobs", "Compile jobs", "", e_runtime_option::text, 0, "Parallel compilation jobs; blank uses the backend default."},
        {"numeric_sif_poll_limit", "SIF poll limit", "2048", e_runtime_option::text, 0, "Maximum SIF polls; positive 32-bit integer."},
        {"numeric_loop_yield_resumes", "Loop watchdog resumes", "16", e_runtime_option::text, 0, "Loop watchdog resume limit; zero is allowed."},
        {"runtime_iop_aot_enabled", "Use IOP AOT", "0", e_runtime_option::toggle, 0, "Enable native IOP AOT modules using the specified path."},
        {"runtime_iop_aot", "IOP AOT library/directory", "generated/iop/aot/modules", e_runtime_option::either, 0, "Existing AOT library or directory; first build can use an OUT/modules directory with capture enabled."},
        {"runtime_iop_capture_enabled", "Capture linked IRX modules", "0", e_runtime_option::toggle, 0, "Capture linked IRX modules to the selected directory."},
        {"runtime_iop_capture", "IRX capture directory", "generated/iop/capture", e_runtime_option::directory, 0, "Destination for linked IRX module capture."},
        {"runtime_iop_verify", "Verify IOP AOT", "0", e_runtime_option::toggle, 1, "Verify existing IOP AOT execution; diagnostic only."},
        {"runtime_trace_ipu", "Trace IPU", "0", e_runtime_option::toggle, 1, "Enable IPU tracing."},
        {"runtime_trace_cdvd", "Trace CDVD", "0", e_runtime_option::toggle, 1, "Enable CDVD tracing."},
        {"runtime_trace_rpc_reject", "Trace rejected RPC", "0", e_runtime_option::toggle, 1, "Trace rejected RPC commands."},
        {"runtime_trace_iop_threads", "Dump IOP threads", "0", e_runtime_option::toggle, 1, "Dump IOP thread information at exit."},
        {"runtime_trace_iop_sema_enabled", "Trace IOP semaphores", "0", e_runtime_option::toggle, 1, "Enable semaphore tracing using the specified limit."},
        {"runtime_trace_iop_sema", "Semaphore trace limit", "128", e_runtime_option::text, 1, "Maximum semaphore trace entries; unsigned 32-bit integer."},
        {"runtime_trace_rpc_args_enabled", "Trace RPC arguments", "0", e_runtime_option::toggle, 1, "Enable RPC argument tracing for the selected server ID."},
        {"runtime_trace_rpc_args", "Trace RPC server ID", "0x80000593", e_runtime_option::text, 1, "RPC server ID in decimal or hexadecimal."},
        {"runtime_frame_dir_enabled", "Dump frames", "0", e_runtime_option::toggle, 1, "Enable periodic frame dumps during supported graphical or snapshot sessions."},
        {"runtime_frame_dir", "Frame dump directory", "runtime/frames", e_runtime_option::directory, 1, "Destination directory for frame dumps."},
        {"runtime_frame_interval", "Frame dump interval", "60", e_runtime_option::text, 1, "Frame dump interval in guest fields; positive 32-bit integer."},
        {"runtime_dump_ram_enabled", "Dump EE RAM", "0", e_runtime_option::toggle, 1, "Enable EE RAM dump output."},
        {"runtime_dump_ram", "EE RAM dump file", "runtime/ee-ram.bin", e_runtime_option::file, 1, "Destination file for EE RAM dump."},
        {"numeric_ps2_dispatch_trace_every", "Trace every N dispatches", "1024", e_runtime_option::text, 1, "Dispatch trace sampling interval; positive 32-bit integer."},
        {"numeric_ps2_report_snapshot_ms", "Report snapshot interval (ms)", "2000", e_runtime_option::text, 1, "Report snapshot interval in milliseconds; 0 to 60000."},
        {"diagnostic_ps2_watch_word", "Watch guest word", "", e_runtime_option::text, 1, "Optional four-byte-aligned 32-bit guest address to watch."},
        {"diagnostic_ps2_trace_store", "Trace guest stores", "", e_runtime_option::text, 1, "Optional four-byte-aligned 32-bit guest store address to trace."},
        {"diagnostic_ps2_trace_v0", "Trace V0 writes (range)", "", e_runtime_option::text, 1, "Optional aligned START:END address range, at most 0x2000 bytes."},
        {"hybrid_toggle", "Executable toggle fields", "", e_runtime_option::text, -1, "Scheduled executable patch toggle fields."},
        {"hybrid_data_toggle", "RAM toggle fields", "", e_runtime_option::text, -1, "Scheduled RAM patch toggle fields."},
    };

    inline t_settings runtime_defaults()
    {
        t_settings result;
        for (const auto& option : runtime_options)
        {
            result.emplace(option.key, option.initial);
        }
        return result;
    }

    inline t_settings restore_runtime_settings(const t_settings& settings)
    {
        auto result = runtime_defaults();
        for (const auto& option : runtime_options)
        {
            const auto found = settings.find(option.key);
            if (found == settings.end())
            {
                continue;
            }
            const auto& value = found->second;
            if (option.kind == e_runtime_option::toggle && value != "0" && value != "1")
            {
                continue;
            }
            if (option.kind == e_runtime_option::session &&
                std::find(std::begin(session_modes), std::end(session_modes), value) == std::end(session_modes))
            {
                continue;
            }
            if (option.kind == e_runtime_option::pad &&
                std::find(std::begin(pad_modes), std::end(pad_modes), value) == std::end(pad_modes))
            {
                continue;
            }
            result[option.key] = value;
        }
        return result;
    }
}
