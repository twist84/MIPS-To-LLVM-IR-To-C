#pragma once

#include <algorithm>
#include <cmath>

namespace launcher
{
    struct s_ui_metrics
    {
        static constexpr int minimum_width = 1000;
        static constexpr int minimum_height = 760;
        float scale = 1.0f;
        int width{}, height{};

        static s_ui_metrics from_window(int pixel_width, int pixel_height, float dpi)
        {
            // Keep the existing minimum logical content area usable even on
            // a small high-DPI monitor or when restoring a smaller window.
            const float fit = std::min(static_cast<float>(pixel_width) / minimum_width,
                                       static_cast<float>(pixel_height) / minimum_height);
            const float requested = std::isfinite(dpi) ? std::clamp(dpi, 1.0f, 3.0f) : 1.0f;
            const float scale = std::max(1.0f, std::min(requested, fit));
            return {scale, static_cast<int>(std::floor(static_cast<float>(pixel_width) / scale)),
                           static_cast<int>(std::floor(static_cast<float>(pixel_height) / scale))};
        }

        int pixel(float value) const
        {
            return static_cast<int>(std::lround(value * scale));
        }

        float logical(float value) const
        {
            return value / scale;
        }
    };
}
