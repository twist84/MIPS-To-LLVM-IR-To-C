#pragma once

#define CloseWindow mips_raylib_close_window
#include <raylib.h>
#undef CloseWindow

#include "hover_tip.h"
#include "ui_metrics.h"

#include <string>
#include <string_view>

namespace launcher::ui_detail
{
    inline constexpr Color background{20, 24, 30, 255};
    inline constexpr Color panel{30, 36, 44, 255};
    inline constexpr Color border{65, 74, 86, 255};
    inline constexpr Color ink{232, 237, 243, 255};
    inline constexpr Color muted{160, 173, 189, 255};
    inline constexpr Color accent{65, 132, 224, 255};

    extern Font ui_font;
    extern Font log_font;
    extern s_ui_metrics ui_metrics;
    extern bool accept_ui_input;
    extern c_hover_tip hover_tip;

    void initialise_fonts();
    void release_fonts();
    void refresh_ui_metrics();
    int ui_width();
    int ui_height();
    Vector2 ui_mouse();
    Rectangle pixel_rect(Rectangle rect);
    void ui_rectangle_rec(Rectangle rect, Color color);
    void ui_rectangle(int x, int y, int width, int height, Color color);
    void ui_rectangle_lines_ex(Rectangle rect, float thickness, Color color);
    void ui_rectangle_lines(int x, int y, int width, int height, Color color);
    void ui_line(int x1, int y1, int x2, int y2, Color color);
    void ui_draw_text(Font font, const char* text, Vector2 position, float size, float spacing, Color color);
    void ui_scissor(int x, int y, int width, int height);
    void draw_text(const char* text, int x, int y, int size, Color color);
    void clipped_text(const std::string& text, int x, int y, int width, int height,
                      int size, Color color, bool monospace = false);
    void offer_tip(Rectangle rect, std::string_view identity, std::string_view help);
    void draw_tip(int width, int height);
    bool button(Rectangle rect, const char* text, bool enabled = true, bool selected = false,
                std::string_view help = {});
}
