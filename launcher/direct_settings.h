#pragma once

#include "settings.h"

#include <array>
#include <string>
#include <vector>

namespace launcher
{
    using t_direct_arguments = std::array<std::vector<std::string>, 3>;

    inline void restore_direct_arguments(const t_settings& settings, t_direct_arguments& arguments)
    {
        for (std::size_t i = 0; i < arguments.size(); ++i)
        {
            arguments[i].clear();
            if (const auto found = settings.find("direct_argv_" + std::to_string(i)); found != settings.end())
            {
                if (const auto values = launcher::unpack_names(found->second, false, false);
                    values && values->size() <= 256)
                {
                    arguments[i] = *values;
                }
            }
        }
    }

    inline bool append_direct_arguments(t_settings& settings, const t_direct_arguments& arguments)
    {
        for (std::size_t i = 0; i < arguments.size(); ++i)
        {
            const auto argv = launcher::pack_names(arguments[i]);
            if (argv.size() > 8192)
            {
                return false;
            }
            settings.emplace("direct_argv_" + std::to_string(i), argv);
        }
        return true;
    }
}
