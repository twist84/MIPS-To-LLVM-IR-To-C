#pragma once

#include "settings.h"

namespace launcher
{
    struct s_window_placement
    {
        int x{}, y{}, width{}, height{};
        bool maximized{};
    };

    inline std::optional<s_window_placement> restore_window_settings(const t_settings& settings)
    {
        constexpr int invalid = -65536;
        const int x = bounded_setting(settings, "window_x", invalid, -32768, 32768);
        const int y = bounded_setting(settings, "window_y", invalid, -32768, 32768);
        const int width = bounded_setting(settings, "window_width", invalid, 1000, 16384);
        const int height = bounded_setting(settings, "window_height", invalid, 760, 16384);
        const int maximized = bounded_setting(settings, "window_maximized", invalid, 0, 1);
        if (x == invalid || y == invalid || width == invalid || height == invalid || maximized == invalid)
        {
            return std::nullopt;
        }
        return s_window_placement{x, y, width, height, maximized != 0};
    }

    inline void save_window_settings(t_settings& settings, const s_window_placement& placement)
    {
        settings["window_x"] = std::to_string(placement.x);
        settings["window_y"] = std::to_string(placement.y);
        settings["window_width"] = std::to_string(placement.width);
        settings["window_height"] = std::to_string(placement.height);
        settings["window_maximized"] = std::to_string(placement.maximized);
    }
}
