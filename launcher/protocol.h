#pragma once

#include <algorithm>
#include <charconv>
#include <utility>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace launcher
{
    struct s_patch_group
    {
        std::string name;
        std::string kind;
        std::string aspect;
        std::string description;
        unsigned writes{};
        bool boot{};
        bool restart_only{};
        std::vector<std::string> incompatible;
    };

    struct s_catalogue
    {
        std::string key;
        std::vector<s_patch_group> groups;
    };

    inline bool contains_name(const std::vector<std::string>& names, std::string_view name)
    {
        return std::find(names.begin(), names.end(), name) != names.end();
    }

    // Length-prefixed UTF-8 names: no delimiter restrictions on PNACH names.
    inline std::string pack_names(const std::vector<std::string>& names)
    {
        std::string result;
        for (const auto& name : names)
        {
            result += std::to_string(name.size()) + ":" + name;
        }
        return result;
    }

    inline std::optional<std::vector<std::string>> unpack_names(std::string_view value,
                                                               bool unique = true, bool nonempty = true)
    {
        std::vector<std::string> result;
        while (!value.empty())
        {
            const auto colon = value.find(':');
            if (colon == std::string_view::npos || result.size() >= 4096)
            {
                return std::nullopt;
            }
            std::size_t length{};
            const auto end = value.data() + colon;
            const auto count = std::from_chars(value.data(), end, length);
            value.remove_prefix(colon + 1);
            if (count.ec != std::errc{} || count.ptr != end || (nonempty && !length) ||
                length > value.size() || (unique && contains_name(result, value.substr(0, length))))
            {
                return std::nullopt;
            }
            result.emplace_back(value.substr(0, length));
            value.remove_prefix(length);
        }
        return result;
    }

    inline std::wstring quote_argument(std::wstring_view value)
    {
        // CommandLineToArgvW / CRT rules, including trailing backslashes.
        std::wstring result = L"\"";
        std::size_t slashes = 0;
        for (wchar_t ch : value)
        {
            if (ch == L'\\')
            {
                ++slashes;
                continue;
            }
            result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            result.push_back(ch);
            slashes = 0;
        }
        result.append(slashes * 2, L'\\');
        result.push_back(L'"');
        return result;
    }

    inline int hex_digit(char ch)
    {
        if (ch >= '0' && ch <= '9')
        {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f')
        {
            return ch - 'a' + 10;
        }
        return -1;
    }

    inline std::optional<std::string> decode_field(std::string_view value)
    {
        if (value.size() % 2 != 0)
        {
            return std::nullopt;
        }
        std::string result;
        for (std::size_t i = 0; i < value.size(); i += 2)
        {
            const int high = hex_digit(value[i]);
            const int low = hex_digit(value[i + 1]);
            if (high < 0 || low < 0)
            {
                return std::nullopt;
            }
            const int byte = high * 16 + low;
            if (byte < 32 || byte == 127)
            {
                return std::nullopt;
            }
            result.push_back(static_cast<char>(byte));
        }
        return result;
    }

    inline std::optional<std::vector<std::string>> parse_direct_transport(std::istream& stream)
    {
        std::string line;
        if (!std::getline(stream, line))
        {
            return std::nullopt;
        }
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        if (line != "MIPS_DIRECT_ARGV_V1")
        {
            return std::nullopt;
        }
        std::vector<std::string> result;
        while (std::getline(stream, line))
        {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line == "END")
            {
                return stream.peek() == std::char_traits<char>::eof() ?
                    std::optional<std::vector<std::string>>(std::move(result)) : std::nullopt;
            }
            if (line.size() > 65534 || result.size() >= 256)
            {
                return std::nullopt;
            }
            const auto value = decode_field(line);
            if (!value)
            {
                return std::nullopt;
            }
            result.push_back(*value);
        }
        return std::nullopt;
    }

    inline std::optional<s_catalogue> parse_catalogue(std::istream& stream)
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
        if (!read_line() || line != "MIPS_PATCH_CATALOGUE_V3" || !read_line())
        {
            return std::nullopt;
        }
        s_catalogue result{};
        result.key = line;
        if (line.size() != 129 || line[64] != ':')
        {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < line.size(); ++i)
        {
            if (i != 64 && hex_digit(line[i]) < 0)
            {
                return std::nullopt;
            }
        }
        while (read_line())
        {
            if (line == "END")
            {
                if (stream.peek() != std::char_traits<char>::eof())
                {
                    return std::nullopt;
                }
                return result;
            }
            std::vector<std::string_view> fields;
            std::string_view rest(line);
            for (;;)
            {
                const auto tab = rest.find('\t');
                fields.push_back(rest.substr(0, tab));
                if (tab == std::string_view::npos)
                {
                    break;
                }
                rest.remove_prefix(tab + 1);
            }
            if (fields.size() != 8 || result.groups.size() >= 4096)
            {
                return std::nullopt;
            }
            const auto name = decode_field(fields[0]);
            const auto description = decode_field(fields[4]);
            const auto conflicts = decode_field(fields[6]);
            const auto incompatible = conflicts ? unpack_names(*conflicts) : std::nullopt;
            unsigned writes = 0;
            const auto count = std::from_chars(fields[2].data(), fields[2].data() + fields[2].size(), writes);
            if (!name || name->empty() || !description || !incompatible ||
                (fields[5] != "0" && fields[5] != "1") ||
                (fields[7] != "0" && fields[7] != "1") || contains_name(*incompatible, *name) ||
                count.ec != std::errc{} ||
                count.ptr != fields[2].data() + fields[2].size() ||
                (fields[1] != "executable" && fields[1] != "ram" && fields[1] != "mixed" &&
                 fields[1] != "review" && fields[1] != "empty") ||
                (fields[3] != "" && fields[3] != "4:3" && fields[3] != "16:9" &&
                 fields[3] != "21:9" && fields[3] != "32:9"))
            {
                return std::nullopt;
            }
            for (const auto& group : result.groups)
            {
                if (group.name == *name)
                {
                    return std::nullopt;
                }
            }
            result.groups.push_back({*name, std::string(fields[1]), std::string(fields[3]),
                                     *description, writes, fields[5] == "1", fields[7] == "1", *incompatible});
        }
        return std::nullopt; // Truncated catalogue.
    }
}
