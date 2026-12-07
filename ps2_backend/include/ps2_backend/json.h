#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace ps2_backend
{
    using t_json = nlohmann::json;

    // Strict UTF-8 JSON, no duplicate keys, bounded nesting and input.
    t_json parse_json(std::string_view text);
    // Exact types: never coerce strings, floats, booleans or negative counts.
    const t_json::object_t& json_object(const t_json& value);
    const t_json::array_t& json_array(const t_json& value);
    const std::string& json_text(const t_json& value);
    std::uint64_t json_unsigned(const t_json& value);
    bool json_boolean(const t_json& value);

    // Python json.dumps(sort_keys=True, separators=(",", ":"), ensure_ascii=True)
    // for integer-valued receipt identities. Floating-point values are refused.
    std::string canonical_json(const t_json& value);
}
