#include "ps2_backend/options.h"
#include "ps2_backend/json.h"
#include "ps2_backend/settings.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <set>
#include <stdexcept>

namespace ps2_backend
{
    namespace
    {
        struct s_option
        {
            const char* key;
            const char* initial;
            bool toggle;
        };

        constexpr s_option option_table[]{
            {"session_mode", "Full replay", false},
            {"pad_profile", "Neutral", false},
            {"unpatched_orc", "0", true},
            {"window", "1", true},
            {"snapshot", "1", true},
            {"accept_ir", "0", true},
            {"cache_miss_resume", "1", true},
            {"precompile_all", "1", true},
            {"fast_overlays", "1", true},
            {"runtime_idle_skip", "1", true},
            {"numeric_ps2_pad0_cross_first_poll", "200", false},
            {"numeric_ps2_pad0_cross_poll_count", "8", false},
            {"runtime_pad_script", "200:8:cross", false},
            {"numeric_max_expansion_dispatches", "4294967295", false},
            {"numeric_max_replay_dispatches", "4294967295", false},
            {"numeric_boot_timeout_seconds", "86400", false},
            {"numeric_expansion_passes", "8", false},
            {"numeric_expansion_per_pass", "128", false},
            {"numeric_emit_jobs", "", false},
            {"numeric_sif_poll_limit", "2048", false},
            {"numeric_loop_yield_resumes", "16", false},
            {"runtime_iop_aot_enabled", "0", true},
            {"runtime_iop_aot", "generated/iop/aot/modules", false},
            {"runtime_iop_capture_enabled", "0", true},
            {"runtime_iop_capture", "generated/iop/capture", false},
            {"runtime_iop_verify", "0", true},
            {"runtime_trace_ipu", "0", true},
            {"runtime_trace_cdvd", "0", true},
            {"runtime_trace_rpc_reject", "0", true},
            {"runtime_trace_iop_threads", "0", true},
            {"runtime_trace_iop_sema_enabled", "0", true},
            {"runtime_trace_iop_sema", "128", false},
            {"runtime_trace_rpc_args_enabled", "0", true},
            {"runtime_trace_rpc_args", "0x80000593", false},
            {"runtime_frame_dir_enabled", "0", true},
            {"runtime_frame_dir", "runtime/frames", false},
            {"runtime_frame_interval", "60", false},
            {"runtime_dump_ram_enabled", "0", true},
            {"runtime_dump_ram", "runtime/ee-ram.bin", false},
            {"numeric_ps2_dispatch_trace_every", "1024", false},
            {"numeric_ps2_report_snapshot_ms", "2000", false},
            {"diagnostic_ps2_watch_word", "", false},
            {"diagnostic_ps2_trace_store", "", false},
            {"diagnostic_ps2_trace_v0", "", false},
            {"hybrid_toggle", "", false},
            {"hybrid_data_toggle", "", false},
        };

        constexpr std::string_view session_modes[]{"Full replay", "Automatic", "Quick probe",
            "Matched neutral/Cross", "Recover translation cache"};
        constexpr std::string_view pad_profiles[]{"Neutral", "Cross replay", "Custom", "Scripted"};

        std::string_view trim(std::string_view value)
        {
            const auto first = value.find_first_not_of(" \t\r\n\v\f");
            if (first == value.npos)
            {
                return {};
            }
            return value.substr(first, value.find_last_not_of(" \t\r\n\v\f") - first + 1);
        }

        std::vector<std::string_view> split(std::string_view value, char separator)
        {
            std::vector<std::string_view> result;
            for (;;)
            {
                const auto next = value.find(separator);
                result.push_back(value.substr(0, next));
                if (next == value.npos)
                {
                    break;
                }
                value.remove_prefix(next + 1);
            }
            return result;
        }

        std::uint64_t decimal(std::string_view value, std::uint64_t minimum,
                              std::uint64_t maximum)
        {
            if (value.empty())
            {
                throw std::runtime_error("empty decimal value");
            }
            std::uint64_t number{};
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
            if (value.empty() || parsed.ec != std::errc{} ||
                parsed.ptr != value.data() + value.size() || number < minimum || number > maximum)
            {
                throw std::runtime_error("invalid decimal value or numeric limit");
            }
            return number;
        }

        std::uint32_t guest_number(std::string_view value, bool auto_base)
        {
            value = trim(value);
            if (value.starts_with("+"))
            {
                value.remove_prefix(1);
            }
            int base = 10;
            if (value.starts_with("0x") || value.starts_with("0X"))
            {
                value.remove_prefix(2);
                base = 16;
            }
            else if (auto_base && (value.starts_with("0b") || value.starts_with("0B")))
            {
                value.remove_prefix(2);
                base = 2;
            }
            else if (auto_base && (value.starts_with("0o") || value.starts_with("0O")))
            {
                value.remove_prefix(2);
                base = 8;
            }
            else if (auto_base && value.size() > 1 && value.front() == '0' &&
                value.find_first_not_of('0') != value.npos)
            {
                throw std::runtime_error("ambiguous leading zero in guest address");
            }
            if (value.empty())
            {
                throw std::runtime_error("empty guest number");
            }
            std::uint32_t number{};
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number, base);
            if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
            {
                throw std::runtime_error("invalid 32-bit guest number");
            }
            return number;
        }

        std::string hex_address(std::uint32_t address)
        {
            if ((address & 3u) != 0)
            {
                throw std::runtime_error("guest address must be four-byte aligned");
            }
            constexpr char digits[] = "0123456789abcdef";
            std::string result = "0x";
            for (int shift = 28; shift >= 0; shift -= 4)
            {
                result.push_back(digits[(address >> shift) & 15u]);
            }
            return result;
        }

        struct s_numeric
        {
            const char* key;
            const char* environment;
            std::uint64_t minimum, maximum;
            bool cross;
        };

        constexpr auto u32_max = std::numeric_limits<std::uint32_t>::max();
        constexpr auto u64_max = std::numeric_limits<std::uint64_t>::max();
        constexpr s_numeric numbers[]{
            {"numeric_ps2_pad0_cross_first_poll", "PS2_PAD0_CROSS_FIRST_POLL", 1, u32_max, true},
            {"numeric_ps2_pad0_cross_poll_count", "PS2_PAD0_CROSS_POLL_COUNT", 1, 120, true},
            {"numeric_max_expansion_dispatches", "MAX_EXPANSION_DISPATCHES", 1, u32_max, false},
            {"numeric_max_replay_dispatches", "MAX_REPLAY_DISPATCHES", 1, u32_max, false},
            {"numeric_boot_timeout_seconds", "BOOT_TIMEOUT_SECONDS", 1, u64_max, false},
            {"numeric_expansion_passes", "EXPANSION_PASSES", 1, 64, false},
            {"numeric_expansion_per_pass", "EXPANSION_PER_PASS", 1, 1024, false},
            {"numeric_emit_jobs", "EMIT_JOBS", 1, u64_max, false},
            {"numeric_sif_poll_limit", "SIF_POLL_LIMIT", 1, u32_max, false},
            {"numeric_loop_yield_resumes", "LOOP_YIELD_RESUMES", 0, u32_max, false},
            {"numeric_ps2_dispatch_trace_every", "PS2_DISPATCH_TRACE_EVERY", 1, u32_max, false},
            {"numeric_ps2_report_snapshot_ms", "PS2_REPORT_SNAPSHOT_MS", 0, 60000, false},
        };
    }

    t_options runtime_defaults()
    {
        t_options result;
        for (const auto& option : option_table)
        {
            result.emplace(option.key, option.initial);
        }
        return result;
    }

    t_options migrate_legacy_runtime_settings(const t_json& saved)
    {
        json_object(saved);
        const auto lookup = [](const t_json& object, const std::string& key) -> t_json
        {
            if (object.is_object())
            {
                const auto found = object.find(key);
                if (found != object.end())
                {
                    return *found;
                }
            }
            return nullptr;
        };
        const auto numeric = lookup(saved, "numeric");
        const auto diagnostics = lookup(saved, "diagnostics");
        t_options result;
        for (const auto& option : option_table)
        {
            const std::string key(option.key);
            t_json raw;
            if (key == "unpatched_orc")
            {
                raw = lookup(saved, "patch_launch_mode") == "Unpatched (ORC JIT)";
            }
            else if (key.starts_with("numeric_"))
            {
                auto env_key = key.substr(8);
                for (auto& ch : env_key)
                {
                    if (ch >= 'a' && ch <= 'z')
                    {
                        ch = static_cast<char>(ch - 'a' + 'A');
                    }
                }
                raw = lookup(numeric, env_key);
                if (raw.is_null() && (env_key == "MAX_EXPANSION_DISPATCHES" ||
                                      env_key == "MAX_REPLAY_DISPATCHES"))
                {
                    raw = lookup(numeric, "MAX_DISPATCHES");
                }
            }
            else if (key.starts_with("diagnostic_"))
            {
                const char* label = key == "diagnostic_ps2_watch_word" ? "Watch guest word" :
                    key == "diagnostic_ps2_trace_store" ? "Trace guest stores" : "Trace V0 writes";
                raw = lookup(diagnostics, label);
            }
            else if (key.starts_with("runtime_"))
            {
                const auto old = key.substr(8);
                raw = lookup(saved, old);
                if (old.ends_with("_enabled") && raw.is_null())
                {
                    const auto previous = lookup(saved, old.substr(0, old.size() - 8));
                    raw = previous.is_string() && !trim(json_text(previous)).empty();
                }
            }
            else
            {
                raw = lookup(saved, key == "session_mode" ? "mode" :
                                    key == "pad_profile" ? "pad" : key);
            }
            if (option.toggle)
            {
                if (raw.is_boolean())
                {
                    result.emplace(key, json_boolean(raw) ? "1" : "0");
                }
            }
            else if (raw.is_string())
            {
                const auto& value = json_text(raw);
                if (value.size() > 8192 || std::any_of(value.begin(), value.end(),
                    [](unsigned char ch) { return ch < 32 || ch == 127; }) ||
                    (key == "session_mode" && std::find(std::begin(session_modes),
                        std::end(session_modes), value) == std::end(session_modes)) ||
                    (key == "pad_profile" && std::find(std::begin(pad_profiles),
                        std::end(pad_profiles), value) == std::end(pad_profiles)))
                {
                    continue;
                }
                result.emplace(key, value);
            }
        }
        return result;
    }

    t_options parse_runtime_options(std::span<const std::string> arguments)
    {
        auto result = runtime_defaults();
        std::set<std::string> seen;
        for (const auto& argument : arguments)
        {
            const auto equals = argument.find('=');
            const auto key = argument.substr(0, equals);
            const auto option = std::find_if(std::begin(option_table), std::end(option_table),
                [&](const auto& item) { return key == item.key; });
            if (equals == argument.npos || option == std::end(option_table) || !seen.insert(key).second)
            {
                throw std::runtime_error("invalid native runtime option: " + key);
            }
            const auto value = argument.substr(equals + 1);
            if (value.size() > 8192 || std::any_of(value.begin(), value.end(),
                [](unsigned char ch) { return ch < 32 || ch == 127; }) ||
                (option->toggle && value != "0" && value != "1"))
            {
                throw std::runtime_error("invalid native runtime option: " + key);
            }
            result.at(key) = value;
        }
        if (std::find(std::begin(session_modes), std::end(session_modes), result.at("session_mode")) ==
                std::end(session_modes) ||
            std::find(std::begin(pad_profiles), std::end(pad_profiles), result.at("pad_profile")) ==
                std::end(pad_profiles))
        {
            throw std::runtime_error("invalid native session or input profile");
        }
        return result;
    }

    std::vector<std::uint32_t> parse_hybrid_fields(std::string_view value)
    {
        std::vector<std::uint32_t> result;
        if (!trim(value).empty())
        {
            for (const auto part : split(value, ','))
            {
                const auto field = static_cast<std::uint32_t>(decimal(trim(part), 2, u32_max));
                if (result.size() == 64 || (!result.empty() && field <= result.back()))
                {
                    throw std::runtime_error("toggle fields must be strictly increasing (maximum 64)");
                }
                result.push_back(field);
            }
        }
        return result;
    }

    std::string validate_pad_script(std::string_view value)
    {
        std::string text(value);
        std::replace(text.begin(), text.end(), ';', ',');
        constexpr std::string_view buttons[]{"select", "l3", "r3", "start", "up", "right",
            "down", "left", "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square"};
        std::string result;
        std::size_t count = 0;
        for (const auto step : split(text, ','))
        {
            if (step.empty())
            {
                continue;
            }
            const auto parts = split(step, ':');
            if (++count > 256 || parts.size() != 3 || parts[0].size() > 9 || parts[1].size() > 9)
            {
                throw std::runtime_error("invalid pad script step");
            }
            decimal(parts[0], 1, 999999999);
            decimal(parts[1], 1, 600);
            for (const auto name : split(parts[2], '+'))
            {
                std::string lower(name);
                for (char& ch : lower)
                {
                    if (ch >= 'A' && ch <= 'Z')
                    {
                        ch = static_cast<char>(ch + ('a' - 'A'));
                    }
                }
                if (std::find(std::begin(buttons), std::end(buttons), lower) == std::end(buttons))
                {
                    throw std::runtime_error("invalid pad button");
                }
            }
            if (!result.empty())
            {
                result.push_back(',');
            }
            result += step;
        }
        if (count == 0)
        {
            throw std::runtime_error("pad script requires 1-256 steps");
        }
        return result;
    }

    s_session_options plan_session_core(const t_options& options)
    {
        // Revalidate library callers as well as CLI inputs.
        std::vector<std::string> values;
        for (const auto& [key, value] : options)
        {
            values.push_back(key + "=" + value);
        }
        const auto config = parse_runtime_options(values);
        const auto get = [&](const char* key) -> const std::string& { return config.at(key); };
        const auto enabled = [&](const char* key) { return get(key) == "1"; };
        const auto& mode = get("session_mode");
        const auto& pad = get("pad_profile");
        const bool recover = mode == "Recover translation cache";
        const bool matched = mode == "Matched neutral/Cross";
        const bool graphical = mode == "Full replay" || mode == "Automatic";
        const bool expansion = !recover && !matched;
        s_session_options plan;
        auto& args = plan.arguments;
        auto& env = plan.environment;
        if (mode == "Full replay")
        {
            args.emplace_back("--full");
        }
        else if (mode == "Quick probe")
        {
            args.emplace_back("--quick");
        }
        else if (matched)
        {
            args.emplace_back("--matched");
        }
        else if (recover)
        {
            args.emplace_back("--recover-cache");
            if (enabled("accept_ir"))
            {
                args.emplace_back("--accept-new-ir");
            }
        }
        if (expansion)
        {
            if (!enabled("cache_miss_resume"))
            {
                args.emplace_back("--replay-after-expand");
            }
            else if (!enabled("fast_overlays"))
            {
                args.emplace_back("--live-full-relink");
            }
            env["PRECOMPILE_ALL"] = get("precompile_all");
            constexpr std::pair<const char*, const char*> diagnostics[]{
                {"diagnostic_ps2_watch_word", "PS2_WATCH_WORD"},
                {"diagnostic_ps2_trace_store", "PS2_TRACE_STORE"},
                {"diagnostic_ps2_trace_v0", "PS2_TRACE_V0"}
            };
            for (const auto& [key, destination] : diagnostics)
            {
                const auto raw = trim(get(key));
                if (raw.empty())
                {
                    continue;
                }
                if (std::string_view(destination) == "PS2_TRACE_V0")
                {
                    const auto parts = split(raw, ':');
                    if (parts.size() != 2)
                    {
                        throw std::runtime_error("trace V0 requires START:END");
                    }
                    const auto first = guest_number(parts[0], true);
                    const auto last = guest_number(parts[1], true);
                    if (first > last || last - first > 0x2000)
                    {
                        throw std::runtime_error("trace V0 range exceeds 0x2000");
                    }
                    env[destination] = hex_address(first) + ":" + hex_address(last);
                }
                else
                {
                    env[destination] = hex_address(guest_number(raw, true));
                }
            }
            if (pad == "Neutral")
            {
                args.emplace_back("--neutral");
            }
            else if (pad == "Cross replay")
            {
                args.emplace_back("--cross");
            }
        }
        if (graphical)
        {
            env["EE_WEBGPU_WINDOW"] = get("window");
            env["EE_WEBGPU_SNAPSHOT"] = get("snapshot");
        }
        for (const auto& number : numbers)
        {
            if (number.cross && (!expansion || pad != "Custom"))
            {
                continue;
            }
            const auto raw = trim(get(number.key));
            if (!raw.empty())
            {
                env[number.environment] = std::to_string(decimal(raw, number.minimum, number.maximum));
            }
        }
        if (expansion && pad == "Custom" &&
            (!env.contains("PS2_PAD0_CROSS_FIRST_POLL") || !env.contains("PS2_PAD0_CROSS_POLL_COUNT")))
        {
            throw std::runtime_error("custom Cross pulse requires both poll values");
        }
        if (enabled("unpatched_orc"))
        {
            throw std::runtime_error("ORC bridge validation requires the full session planner");
        }
        if (!recover)
        {
            env["PS2_IDLE_SKIP"] = get("runtime_idle_skip");
            if (!matched && pad == "Scripted")
            {
                env["PS2_PAD0_SCRIPT"] = validate_pad_script(trim(get("runtime_pad_script")));
            }
            constexpr std::pair<const char*, const char*> traces[]{
                {"runtime_trace_ipu", "PS2_TRACE_IPU"}, {"runtime_trace_cdvd", "PS2_TRACE_CDVD"},
                {"runtime_trace_rpc_reject", "PS2_TRACE_RPC_REJECT"},
                {"runtime_trace_iop_threads", "PS2_TRACE_IOP_THREADS"}
            };
            for (const auto& [key, destination] : traces)
            {
                if (enabled(key))
                {
                    env[destination] = "1";
                }
            }
            if (enabled("runtime_trace_iop_sema_enabled"))
            {
                env["PS2_TRACE_IOP_SEMA"] = std::to_string(guest_number(get("runtime_trace_iop_sema"), false));
            }
            if (enabled("runtime_trace_rpc_args_enabled"))
            {
                env["PS2_TRACE_RPC_ARGS"] = std::to_string(guest_number(get("runtime_trace_rpc_args"), false));
            }
            if (enabled("runtime_iop_aot_enabled") || enabled("runtime_iop_verify") ||
                (!matched && (enabled("runtime_iop_capture_enabled") || enabled("runtime_dump_ram_enabled") ||
                    (graphical && (enabled("window") || enabled("snapshot")) && enabled("runtime_frame_dir_enabled")))))
            {
                throw std::runtime_error("path-dependent settings require the full session planner");
            }
        }
        return plan;
    }

    std::string json_string(std::string_view value)
    {
        return t_json(std::string(value)).dump();
    }

    std::string options_json(const t_options& options)
    {
        return t_json(options).dump();
    }

    std::string session_options_json(const s_session_options& options)
    {
        return t_json{{"arguments", options.arguments}, {"environment", options.environment}}.dump();
    }
}
