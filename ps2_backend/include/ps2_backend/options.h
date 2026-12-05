#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ps2_backend
{
    using t_options = std::map<std::string, std::string>;

    t_options runtime_defaults();
    t_options parse_runtime_options(std::span<const std::string> arguments);
    std::vector<std::uint32_t> parse_hybrid_fields(std::string_view value);
    std::string validate_pad_script(std::string_view value);

    // Core session flags and environment only. Path-dependent IOP/capture
    // settings and the ORC bridge are deliberately deferred to the full planner.
    struct s_session_options
    {
        std::vector<std::string> arguments;
        t_options environment;
    };

    s_session_options plan_session_core(const t_options& options);
    std::string json_string(std::string_view value);
    std::string options_json(const t_options& options);
    std::string session_options_json(const s_session_options& options);
}
