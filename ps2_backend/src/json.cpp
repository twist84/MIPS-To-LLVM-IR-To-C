#include "ps2_backend/json.h"

#include <set>
#include <stdexcept>
#include <vector>

namespace ps2_backend
{
    namespace
    {
        void validate_identity(const t_json& value, unsigned depth)
        {
            if (depth > 128 || value.is_number_float() || value.is_binary() || value.is_discarded())
            {
                throw std::runtime_error("unsupported canonical receipt value");
            }
            if (value.is_object() || value.is_array())
            {
                for (const auto& child : value)
                {
                    validate_identity(child, depth + 1);
                }
            }
        }
    }

    t_json parse_json(std::string_view text)
    {
        if (text.size() > 256u * 1024u * 1024u ||
            text.starts_with("\xef\xbb\xbf") || text.find('\0') != text.npos)
        {
            throw std::runtime_error("invalid JSON input");
        }

        // nlohmann/json normally accepts duplicate keys by replacing the
        // earlier value. Reject duplicates before any replacement occurs.
        // The stack contains only currently open objects; arrays need no set.
        std::vector<std::set<std::string>> keys;
        const t_json::parser_callback_t callback = [&](int depth, t_json::parse_event_t event, t_json& parsed)
        {
            if (depth > 128 && event != t_json::parse_event_t::key)
            {
                throw std::runtime_error("JSON nesting limit exceeded");
            }
            switch (event)
            {
                case t_json::parse_event_t::object_start:
                {
                    keys.emplace_back();
                    break;
                }
                case t_json::parse_event_t::key:
                {
                    if (depth > 128 || keys.empty() ||
                        !keys.back().insert(parsed.get_ref<const std::string&>()).second)
                    {
                        throw std::runtime_error("duplicate JSON key or nesting limit exceeded");
                    }
                    break;
                }
                case t_json::parse_event_t::object_end:
                {
                    keys.pop_back();
                    break;
                }
                default:
                {
                    break;
                }
            }
            return true;
        };
        return t_json::parse(text.begin(), text.end(), callback);
    }

    const t_json::object_t& json_object(const t_json& value)
    {
        return value.get_ref<const t_json::object_t&>();
    }

    const t_json::array_t& json_array(const t_json& value)
    {
        return value.get_ref<const t_json::array_t&>();
    }

    const std::string& json_text(const t_json& value)
    {
        return value.get_ref<const std::string&>();
    }

    std::uint64_t json_unsigned(const t_json& value)
    {
        if (!value.is_number_unsigned())
        {
            throw std::runtime_error("expected unsigned JSON integer");
        }
        return value.get<std::uint64_t>();
    }

    bool json_boolean(const t_json& value)
    {
        return value.get_ref<const bool&>();
    }

    std::string canonical_json(const t_json& value)
    {
        validate_identity(value, 0);
        // The default nlohmann::json object uses sorted keys. ASCII escaping,
        // compact separators and integer serialization match Python receipts.
        return value.dump(-1, ' ', true);
    }
}
