#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ps2_backend
{
    struct s_json_number
    {
        std::string text;
        bool operator==(const s_json_number&) const = default;
    };

    struct s_json
    {
        using t_array = std::vector<s_json>;
        using t_object = std::map<std::string, s_json>;
        std::variant<std::nullptr_t, bool, s_json_number, std::string, t_array, t_object> value;

        const t_object& object() const;
        const t_array& array() const;
        const std::string& string() const;
        std::uint64_t unsigned_number() const;
        bool boolean() const;
        const s_json& at(std::string_view key) const;
        bool operator==(const s_json&) const = default;
    };

    // Strict UTF-8 JSON, no duplicate object keys, bounded nesting and input.
    s_json parse_json(std::string_view text);
    // Match Python json.dumps(sort_keys=True, separators=(",", ":"))
    // for integer-valued receipt identities. Refuse float representations.
    std::string canonical_json(const s_json& value);
}
