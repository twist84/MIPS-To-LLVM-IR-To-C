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
    };

    inline constexpr const char* session_modes[] = {"Full replay", "Automatic", "Quick probe", "Matched neutral/Cross", "Recover translation cache"};
    inline constexpr const char* pad_modes[] = {"Neutral", "Cross replay", "Custom", "Scripted"};

    inline constexpr s_runtime_option runtime_options[] = {
        {"session_mode", "Session mode", "Full replay", e_runtime_option::session, 0},
        {"pad_profile", "Controller input", "Neutral", e_runtime_option::pad, 0},
        {"unpatched_orc", "Unpatched ORC JIT", "0", e_runtime_option::toggle, 0},
        {"window", "Game window", "1", e_runtime_option::toggle, 0},
        {"snapshot", "GS snapshots", "1", e_runtime_option::toggle, 0},
        {"accept_ir", "Accept new IR (recovery)", "0", e_runtime_option::toggle, 0},
        {"cache_miss_resume", "Live cache-miss resume", "1", e_runtime_option::toggle, 0},
        {"precompile_all", "Precompile all functions", "1", e_runtime_option::toggle, 0},
        {"fast_overlays", "Fast overlays", "1", e_runtime_option::toggle, 0},
        {"runtime_idle_skip", "Accelerate idle polling", "1", e_runtime_option::toggle, 0},
        {"numeric_ps2_pad0_cross_first_poll", "Cross first poll", "200", e_runtime_option::text, 0},
        {"numeric_ps2_pad0_cross_poll_count", "Cross poll count", "8", e_runtime_option::text, 0},
        {"runtime_pad_script", "Pad script", "200:8:cross", e_runtime_option::text, 0},
        {"numeric_max_expansion_dispatches", "Expansion dispatch limit", "4294967295", e_runtime_option::text, 0},
        {"numeric_max_replay_dispatches", "Replay dispatch limit", "4294967295", e_runtime_option::text, 0},
        {"numeric_boot_timeout_seconds", "Timeout (seconds)", "86400", e_runtime_option::text, 0},
        {"numeric_expansion_passes", "Expansion passes", "8", e_runtime_option::text, 0},
        {"numeric_expansion_per_pass", "Functions per expansion", "128", e_runtime_option::text, 0},
        {"numeric_emit_jobs", "Compile jobs", "", e_runtime_option::text, 0},
        {"numeric_sif_poll_limit", "SIF poll limit", "2048", e_runtime_option::text, 0},
        {"numeric_loop_yield_resumes", "Loop watchdog resumes", "16", e_runtime_option::text, 0},
        {"runtime_iop_aot_enabled", "Use IOP AOT", "0", e_runtime_option::toggle, 0},
        {"runtime_iop_aot", "IOP AOT library/directory", "generated/iop/aot/modules", e_runtime_option::either, 0},
        {"runtime_iop_capture_enabled", "Capture linked IRX modules", "0", e_runtime_option::toggle, 0},
        {"runtime_iop_capture", "IRX capture directory", "generated/iop/capture", e_runtime_option::directory, 0},
        {"runtime_iop_verify", "Verify IOP AOT", "0", e_runtime_option::toggle, 1},
        {"runtime_trace_ipu", "Trace IPU", "0", e_runtime_option::toggle, 1},
        {"runtime_trace_cdvd", "Trace CDVD", "0", e_runtime_option::toggle, 1},
        {"runtime_trace_rpc_reject", "Trace rejected RPC", "0", e_runtime_option::toggle, 1},
        {"runtime_trace_iop_threads", "Dump IOP threads", "0", e_runtime_option::toggle, 1},
        {"runtime_trace_iop_sema_enabled", "Trace IOP semaphores", "0", e_runtime_option::toggle, 1},
        {"runtime_trace_iop_sema", "Semaphore trace limit", "128", e_runtime_option::text, 1},
        {"runtime_trace_rpc_args_enabled", "Trace RPC arguments", "0", e_runtime_option::toggle, 1},
        {"runtime_trace_rpc_args", "Trace RPC server ID", "0x80000593", e_runtime_option::text, 1},
        {"runtime_frame_dir_enabled", "Dump frames", "0", e_runtime_option::toggle, 1},
        {"runtime_frame_dir", "Frame dump directory", "runtime/frames", e_runtime_option::directory, 1},
        {"runtime_frame_interval", "Frame dump interval", "60", e_runtime_option::text, 1},
        {"runtime_dump_ram_enabled", "Dump EE RAM", "0", e_runtime_option::toggle, 1},
        {"runtime_dump_ram", "EE RAM dump file", "runtime/ee-ram.bin", e_runtime_option::file, 1},
        {"numeric_ps2_dispatch_trace_every", "Trace every N dispatches", "1024", e_runtime_option::text, 1},
        {"numeric_ps2_report_snapshot_ms", "Report snapshot interval (ms)", "2000", e_runtime_option::text, 1},
        {"diagnostic_ps2_watch_word", "Watch guest word", "", e_runtime_option::text, 1},
        {"diagnostic_ps2_trace_store", "Trace guest stores", "", e_runtime_option::text, 1},
        {"diagnostic_ps2_trace_v0", "Trace V0 writes (range)", "", e_runtime_option::text, 1},
        {"hybrid_toggle", "Executable toggle fields", "", e_runtime_option::text, -1},
        {"hybrid_data_toggle", "RAM toggle fields", "", e_runtime_option::text, -1},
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
