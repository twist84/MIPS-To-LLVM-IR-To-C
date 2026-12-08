#include "ui_detail.h"
#include "hover_tip.h"
#include "process_win32.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace launcher::ui_detail
{
    static Font ui_font{};
    static Font log_font{};

    static Font load_system_font(const std::filesystem::path& directory,
                          const wchar_t* filename, Font fallback)
    {
        if (directory.empty())
        {
            return fallback;
        }
        const auto path = directory / filename;
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        if (error || size == 0 || size > 32u * 1024u * 1024u)
        {
            return fallback;
        }
        std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
        std::ifstream stream(path, std::ios::binary);
        if (!stream.read(reinterpret_cast<char*>(bytes.data()),
                         static_cast<std::streamsize>(bytes.size())))
        {
            return fallback;
        }
        // Rasterize at three times the normal control size for high-DPI filtering.
        // Include Latin-1 and common UI punctuation in addition to ASCII.
        std::vector<int> glyphs;
        for (int cp = 32; cp <= 255; ++cp)
        {
            glyphs.push_back(cp);
        }
        glyphs.insert(glyphs.end(), {0x2013, 0x2014, 0x2018, 0x2019,
                                    0x201c, 0x201d, 0x2022, 0x2026});
        Font font = LoadFontFromMemory(".ttf", bytes.data(), static_cast<int>(bytes.size()),
                                       48, glyphs.data(), static_cast<int>(glyphs.size()));
        if (font.texture.id == 0 || font.texture.id == GetFontDefault().texture.id)
        {
            return fallback;
        }
        SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
        return font;
    }

    void initialise_fonts()
    {
        const auto directory = launcher::windows_fonts_directory();
        ui_font = load_system_font(directory, L"segoeui.ttf", GetFontDefault());
        if (ui_font.texture.id == GetFontDefault().texture.id)
        {
            ui_font = load_system_font(directory, L"arial.ttf", GetFontDefault());
        }
        log_font = load_system_font(directory, L"consola.ttf", ui_font);
    }

    void release_fonts()
    {
        const auto default_id = GetFontDefault().texture.id;
        if (log_font.texture.id != default_id && log_font.texture.id != ui_font.texture.id)
        {
            UnloadFont(log_font);
        }
        if (ui_font.texture.id != default_id)
        {
            UnloadFont(ui_font);
        }
    }

    static launcher::s_ui_metrics ui_metrics;

    void refresh_ui_metrics()
    {
        ui_metrics = launcher::s_ui_metrics::from_window(GetScreenWidth(), GetScreenHeight(),
                                                         GetWindowScaleDPI().x);
    }

    int ui_width() { return ui_metrics.width; }
    int ui_height() { return ui_metrics.height; }

    Vector2 ui_mouse()
    {
        const auto mouse = GetMousePosition();
        return {ui_metrics.logical(mouse.x), ui_metrics.logical(mouse.y)};
    }

    Rectangle pixel_rect(Rectangle rect)
    {
        const int left = ui_metrics.pixel(rect.x), top = ui_metrics.pixel(rect.y);
        return {static_cast<float>(left), static_cast<float>(top),
                static_cast<float>(ui_metrics.pixel(rect.x + rect.width) - left),
                static_cast<float>(ui_metrics.pixel(rect.y + rect.height) - top)};
    }

    void ui_rectangle_rec(Rectangle rect, Color color)
    {
        DrawRectangleRec(pixel_rect(rect), color);
    }

    void ui_rectangle(int x, int y, int width, int height, Color color)
    {
        ui_rectangle_rec({static_cast<float>(x), static_cast<float>(y),
                          static_cast<float>(width), static_cast<float>(height)}, color);
    }

    void ui_rectangle_lines_ex(Rectangle rect, float thickness, Color color)
    {
        DrawRectangleLinesEx(pixel_rect(rect), thickness * ui_metrics.scale, color);
    }

    void ui_rectangle_lines(int x, int y, int width, int height, Color color)
    {
        ui_rectangle_lines_ex({static_cast<float>(x), static_cast<float>(y),
                              static_cast<float>(width), static_cast<float>(height)}, 1.0f, color);
    }

    void ui_line(int x1, int y1, int x2, int y2, Color color)
    {
        DrawLineEx({static_cast<float>(ui_metrics.pixel(static_cast<float>(x1))),
                    static_cast<float>(ui_metrics.pixel(static_cast<float>(y1)))},
                   {static_cast<float>(ui_metrics.pixel(static_cast<float>(x2))),
                    static_cast<float>(ui_metrics.pixel(static_cast<float>(y2)))},
                   ui_metrics.scale, color);
    }

    void ui_draw_text(Font font, const char* text, Vector2 position, float size, float spacing, Color color)
    {
        DrawTextEx(font, text, {position.x * ui_metrics.scale, position.y * ui_metrics.scale},
                   size * ui_metrics.scale, spacing * ui_metrics.scale, color);
    }

    void ui_scissor(int x, int y, int width, int height)
    {
        const auto rect = pixel_rect({static_cast<float>(x), static_cast<float>(y),
                                      static_cast<float>(width), static_cast<float>(height)});
        BeginScissorMode(static_cast<int>(rect.x), static_cast<int>(rect.y),
                         static_cast<int>(rect.width), static_cast<int>(rect.height));
    }

    void draw_text(const char* text, int x, int y, int size, Color color)
    {
        ui_draw_text(ui_font, text, {static_cast<float>(x), static_cast<float>(y)},
                   static_cast<float>(size), 0.0f, color);
    }

    void clipped_text(const std::string& text, int x, int y, int width, int height,
                      int size, Color color, bool monospace)
    {
        if (width <= 0 || height <= 0)
        {
            return;
        }
        ui_scissor(x, y, width, height);
        ui_draw_text(monospace ? log_font : ui_font, text.c_str(),
                   {static_cast<float>(x), static_cast<float>(y)},
                   static_cast<float>(size), 0.0f, color);
        EndScissorMode();
    }

    static bool accept_ui_input = true;
    static launcher::c_hover_tip hover_tip;

    Font ui_text_font()
    {
        return ui_font;
    }

    Font ui_log_font()
    {
        return log_font;
    }

    bool ui_input_enabled()
    {
        return accept_ui_input;
    }

    void begin_ui_frame(bool interactive)
    {
        accept_ui_input = interactive;
        refresh_ui_metrics();
        hover_tip.begin_frame();
    }

    void end_ui_frame()
    {
        accept_ui_input = true;
    }

    void reset_hover_tip()
    {
        hover_tip.reset();
    }

    void offer_tip(Rectangle rect, std::string_view identity, std::string_view help)
    {
        if (accept_ui_input && IsWindowFocused() &&
            !IsMouseButtonDown(MOUSE_BUTTON_LEFT) &&
            CheckCollisionPointRec(ui_mouse(), rect))
        {
            hover_tip.offer(identity, help, GetTime());
        }
    }

    void draw_tip(int width, int height)
    {
        const auto help = hover_tip.visible(GetTime());
        if (help.empty() || width < 100 || height < 100)
        {
            return;
        }
        const int maximum = std::min(440, width - 24);
        std::istringstream words{std::string(help)};
        std::vector<std::string> lines;
        std::string line;
        for (std::string word; words >> word;)
        {
            const auto next = line.empty() ? word : line + " " + word;
            if (!line.empty() && MeasureTextEx(ui_font, next.c_str(), 16.0f, 0.0f).x >
                static_cast<float>(maximum - 20))
            {
                lines.push_back(line);
                line = word;
            }
            else
            {
                line = next;
            }
        }
        if (!line.empty())
        {
            lines.push_back(line);
        }
        const int max_lines = std::max(1, (height - 32) / 20);
        if (lines.size() > static_cast<std::size_t>(max_lines))
        {
            lines.resize(static_cast<std::size_t>(max_lines));
            lines.back() += "...";
        }
        int tip_width = 0;
        for (const auto& text : lines)
        {
            tip_width = std::max(tip_width, static_cast<int>(std::ceil(
                MeasureTextEx(ui_font, text.c_str(), 16.0f, 0.0f).x)) + 20);
        }
        tip_width = std::clamp(tip_width, 60, maximum);
        const int tip_height = static_cast<int>(lines.size()) * 20 + 12;
        const auto mouse = ui_mouse();
        const int x = std::clamp(static_cast<int>(mouse.x) + 14, 6, width - tip_width - 6);
        const int below = static_cast<int>(mouse.y) + 24;
        const int y = std::clamp(below + tip_height <= height - 6 ? below :
            static_cast<int>(mouse.y) - tip_height - 8, 6, height - tip_height - 6);
        ui_rectangle(x, y, tip_width, tip_height, panel);
        ui_rectangle_lines(x, y, tip_width, tip_height, muted);
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            clipped_text(lines[i], x + 10, y + 6 + static_cast<int>(i) * 20,
                         tip_width - 20, 20, 16, ink);
        }
    }

    bool button(Rectangle rect, const char* text, bool enabled, bool selected,
                std::string_view help)
    {
        offer_tip(rect, text, help);
        const bool hover = accept_ui_input && enabled && CheckCollisionPointRec(ui_mouse(), rect);
        ui_rectangle_rec(rect, selected || hover ? accent : panel);
        ui_rectangle_lines_ex(rect, 1.0f, border);
        clipped_text(text, static_cast<int>(rect.x) + 8, static_cast<int>(rect.y) + 7,
                     static_cast<int>(rect.width) - 16, static_cast<int>(rect.height) - 8,
                     16, enabled ? ink : muted);
        return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    }
}
