#pragma once

#include "protocol.h"

#include <map>
#include <ostream>

namespace launcher
{
    using t_settings = std::map<std::string, std::string>;

    inline std::string encode_field(std::string_view value)
    {
        constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (unsigned char byte : value)
        {
            result.push_back(digits[byte >> 4]);
            result.push_back(digits[byte & 15]);
        }
        return result;
    }

    inline void write_settings(std::ostream& stream, const t_settings& settings)
    {
        stream << "MIPS_LAUNCHER_SETTINGS_V1\n";
        for (const auto& [key, value] : settings)
        {
            stream << key << '\t' << encode_field(value) << '\n';
        }
        stream << "END\n";
    }

    inline std::optional<t_settings> read_settings(std::istream& stream)
    {
        std::string line;
        const auto read_line = [&]()
        {
            if (!std::getline(stream, line))
            {
                return false;
            }
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            return true;
        };
        if (!read_line() || line != "MIPS_LAUNCHER_SETTINGS_V1")
        {
            return std::nullopt;
        }
        t_settings result;
        while (read_line())
        {
            if (line == "END")
            {
                return stream.peek() == std::char_traits<char>::eof() ?
                    std::optional<t_settings>(std::move(result)) : std::nullopt;
            }
            const auto tab = line.find('\t');
            if (tab == std::string::npos || tab == 0 || tab > 64 ||
                line.size() > 16449 || result.size() >= 128)
            {
                return std::nullopt;
            }
            const std::string key = line.substr(0, tab);
            if (key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos)
            {
                return std::nullopt;
            }
            const auto value = decode_field(std::string_view(line).substr(tab + 1));
            if (!value || !result.emplace(key, *value).second)
            {
                return std::nullopt;
            }
        }
        return std::nullopt;
    }

    inline int bounded_setting(const t_settings& settings, const char* key, int fallback, int min, int max)
    {
        const auto entry = settings.find(key);
        if (entry != settings.end())
        {
            const auto& value = entry->second;
            int number = 0;
            const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
            if (result.ec == std::errc{} && result.ptr == value.data() + value.size() &&
                number >= min && number <= max)
            {
                return number;
            }
        }
        return fallback;
    }
}
