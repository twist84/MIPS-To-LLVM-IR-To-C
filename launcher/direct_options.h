#pragma once

#include "protocol.h"

namespace launcher
{
    struct s_direct_option
    {
        std::string group, name, kind, initial, help;
        std::vector<std::string> choices;

        bool required() const
        {
            return kind == "positional" || kind == "required-directory" || kind == "required-output";
        }
    };

    inline std::optional<std::vector<s_direct_option>> parse_direct_options(
        const std::vector<std::string>& records)
    {
        if (records.size() < 2 || records.size() > 128 || records.front() != "MIPS_DIRECT_OPTIONS_V1")
        {
            return std::nullopt;
        }
        std::vector<s_direct_option> result;
        std::vector<std::string> names;
        for (std::size_t i = 1; i < records.size(); ++i)
        {
            const auto fields = unpack_names(records[i], false, false);
            if (!fields || fields->size() != 6)
            {
                return std::nullopt;
            }
            const auto& f = *fields;
            const auto choices = unpack_names(f[5]);
            const auto& kind = f[2];
            if (f[0].empty() || f[1].empty() || f[4].empty() || !choices ||
                contains_name(names, f[1]) ||
                (kind != "positional" && kind != "flag" && kind != "value" &&
                 kind != "directory" && kind != "file" && kind != "output" &&
                 kind != "repeat" && kind != "required-directory" && kind != "required-output") ||
                (kind == "positional" ? f[1].starts_with("-") : !f[1].starts_with("--")) ||
                f[1].find_first_of(" =") != std::string::npos ||
                (kind == "flag" && (!f[3].empty() || !choices->empty())))
            {
                return std::nullopt;
            }
            names.push_back(f[1]);
            result.push_back({f[0], f[1], kind, f[3], f[4], *choices});
        }
        return result;
    }

    struct s_direct_projection
    {
        std::vector<std::vector<std::size_t>> rows;
        std::size_t positionals{};
    };

    // Only canonical forms are editable here. The literal editor remains
    // authoritative for split options, ambiguous positionals and custom argv.
    inline std::optional<s_direct_projection> project_direct(
        const std::vector<s_direct_option>& options, const std::vector<std::string>& args)
    {
        s_direct_projection result;
        result.rows.resize(options.size());
        std::vector<std::size_t> positional;
        for (std::size_t i = 0; i < options.size(); ++i)
        {
            if (options[i].kind == "positional")
            {
                positional.push_back(i);
            }
        }
        bool seen_named = false;
        for (std::size_t i = 0; i < args.size(); ++i)
        {
            const auto& arg = args[i];
            if (!arg.starts_with("--"))
            {
                if (seen_named || arg.starts_with("-") || result.positionals >= positional.size())
                {
                    return std::nullopt;
                }
                result.rows[positional[result.positionals++]].push_back(i);
                continue;
            }
            seen_named = true;
            if (arg == "--")
            {
                return std::nullopt;
            }
            const auto equals = arg.find('=');
            const auto name = arg.substr(0, equals);
            const auto found = std::find_if(options.begin(), options.end(),
                [&](const auto& option) { return option.name == name; });
            if (found == options.end())
            {
                continue; // Unrecognised switches stay byte-for-byte in argv.
            }
            const auto index = static_cast<std::size_t>(found - options.begin());
            if ((found->kind == "flag") != (equals == std::string::npos) ||
                (found->kind != "repeat" && !result.rows[index].empty()))
            {
                return std::nullopt;
            }
            result.rows[index].push_back(i);
        }
        return result;
    }

    inline std::string direct_value(const s_direct_option& option, const std::string& arg)
    {
        return option.kind == "positional" ? arg : arg.substr(option.name.size() + 1);
    }

    inline bool change_direct_value(std::vector<std::string>& args,
        const std::vector<s_direct_option>& options, std::size_t index,
        std::size_t occurrence, std::string_view value, bool remove = false)
    {
        const auto projection = project_direct(options, args);
        if (!projection || index >= options.size())
        {
            return false;
        }
        const auto& option = options[index];
        const auto& rows = projection->rows[index];
        if (occurrence > rows.size() || (occurrence == rows.size() && !rows.empty() && option.kind != "repeat") ||
            value.find_first_of("\r\n\t") != std::string_view::npos ||
            (option.kind == "positional" && value.starts_with("-")))
        {
            return false;
        }
        auto next = args;
        if (remove)
        {
            if (occurrence >= rows.size() ||
                (option.kind == "positional" && rows[occurrence] + 1 != projection->positionals))
            {
                return false;
            }
            next.erase(next.begin() + static_cast<std::ptrdiff_t>(rows[occurrence]));
        }
        else
        {
            const std::string arg = option.kind == "flag" ? option.name :
                option.kind == "positional" ? std::string(value) : option.name + "=" + std::string(value);
            if (occurrence < rows.size())
            {
                next[rows[occurrence]] = arg;
            }
            else if (option.kind == "positional")
            {
                const auto before = static_cast<std::size_t>(std::count_if(options.begin(),
                    options.begin() + static_cast<std::ptrdiff_t>(index),
                    [](const auto& item) { return item.kind == "positional"; }));
                if (before != projection->positionals)
                {
                    return false;
                }
                next.insert(next.begin() + static_cast<std::ptrdiff_t>(before), arg);
            }
            else
            {
                next.push_back(arg);
            }
        }
        if (next.size() > 256 || pack_names(next).size() > 8192 || !project_direct(options, next))
        {
            return false;
        }
        args = std::move(next);
        return true;
    }

    inline std::string direct_form_error(const std::vector<s_direct_option>& options,
                                        const std::vector<std::string>& args)
    {
        const auto projection = project_direct(options, args);
        if (!projection)
        {
            return "Non-canonical arguments: use Literal argv.";
        }
        for (std::size_t i = 0; i < options.size(); ++i)
        {
            const auto& option = options[i];
            const auto& rows = projection->rows[i];
            if (option.required() && rows.empty())
            {
                return option.name + " is required.";
            }
            if (option.kind != "flag")
            {
                for (const auto row : rows)
                {
                    if (direct_value(option, args[row]).empty())
                    {
                        return option.name + " has an empty value; remove it or enter a value.";
                    }
                }
            }
        }
        return {};
    }
}
