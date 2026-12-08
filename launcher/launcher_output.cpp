#include "launcher_detail.h"
#include <rlgl.h>

namespace launcher::app_detail
{
    using namespace launcher::ui_detail;

    void c_launcher::open_log(const std::filesystem::path& path)
    {
        m_log = path;
        m_log_buffer.clear();
        m_session_status.reset();
        m_log_offset = 0;
        m_log_top = 0;
        m_log_x = 0;
        m_log_follow = true;
        m_log_drag = e_scroll_axis::none;
        m_next_log = 0.0;
    }

    void c_launcher::update_log()
    {
        if (m_log.empty() || GetTime() < m_next_log)
        {
            return;
        }
        m_next_log = GetTime() + 0.25;
        std::ifstream stream(m_log, std::ios::binary);
        if (!stream)
        {
            return;
        }
        stream.seekg(0, std::ios::end);
        const std::streamoff size = stream.tellg();
        if (size < 0)
        {
            return;
        }
        if (size < m_log_offset)
        {
            open_log(std::filesystem::path(m_log));
        }
        const auto measure = [&](const std::string& line)
        {
            if (m_running)
            {
                m_session_status.observe(line, GetTime());
            }
            return static_cast<int>(std::ceil(MeasureTextEx(log_font, line.c_str(), 14.0f, 0.0f).x));
        };
        const std::size_t discarded_before = m_log_buffer.discarded();
        stream.seekg(m_log_offset);
        std::array<char, 16384> bytes{};
        // Bound work per update, even for very large existing logs.
        for (int i = 0; i < 16 && m_log_offset < size; ++i)
        {
            const auto wanted = std::min<std::streamoff>(
                static_cast<std::streamoff>(bytes.size()), size - m_log_offset);
            stream.read(bytes.data(), wanted);
            const auto read = stream.gcount();
            if (read <= 0)
            {
                break;
            }
            m_log_offset += read;
            m_log_buffer.append(std::string_view(bytes.data(), static_cast<std::size_t>(read)), measure);
        }
        if (!m_running && m_log_offset == size)
        {
            m_log_buffer.finish(measure);
        }
        const auto discarded = m_log_buffer.discarded() - discarded_before;
        m_log_top -= static_cast<int>(std::min(discarded, static_cast<std::size_t>(std::max(0, m_log_top))));
    }

    void c_launcher::log_scrollbar(Rectangle track, int total, int page, int& offset, e_scroll_axis axis)
    {
        const int limit = std::max(0, total - page);
        const bool horizontal = axis == e_scroll_axis::horizontal;
        const float length = horizontal ? track.width : track.height;
        const float origin = horizontal ? track.x : track.y;
        if (length <= 0.0f)
        {
            return;
        }
        ui_rectangle_rec(track, background);
        const float thumb_size = limit == 0 ? length :
            std::clamp(length * static_cast<float>(page) / static_cast<float>(total),
                       std::min(24.0f, length), length);
        const float travel = length - thumb_size;
        const auto mouse = ui_mouse();
        const float coordinate = horizontal ? mouse.x : mouse.y;
        const auto position = [&]()
        {
            return origin + (limit ? travel * static_cast<float>(offset) /
                                             static_cast<float>(limit) : 0.0f);
        };
        if (accept_ui_input && limit > 0 && travel > 0.0f)
        {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, track))
            {
                const float start = position();
                m_log_drag = axis;
                m_log_grab = coordinate >= start && coordinate <= start + thumb_size ?
                    coordinate - start : thumb_size * 0.5f;
            }
            if (m_log_drag == axis && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
            {
                const float fraction = std::clamp((coordinate - origin - m_log_grab) / travel,
                                                  0.0f, 1.0f);
                offset = static_cast<int>(std::lround(fraction * static_cast<float>(limit)));
                if (!horizontal)
                {
                    m_log_follow = offset == limit;
                }
            }
        }
        Rectangle thumb = track;
        if (horizontal)
        {
            thumb.x = position();
            thumb.width = thumb_size;
        }
        else
        {
            thumb.y = position();
            thumb.height = thumb_size;
        }
        ui_rectangle_rec(thumb, limit ? border : panel);
    }

    void c_launcher::draw_log(int x, int y, int width, int height)
    {
        if (height < 100 || width < 200)
        {
            return;
        }
        const float fx = static_cast<float>(x), fy = static_cast<float>(y);
        if (button({fx, fy, 155, 30}, m_log_follow ? "Follow output: On" : "Follow output: Off",
                   true, m_log_follow, "Automatically scroll to the newest output."))
        {
            m_log_follow = !m_log_follow;
        }
        if (button({fx + 163, fy, 85, 30}, "Latest", true, false, "Jump to the newest output and enable follow mode."))
        {
            m_log_follow = true;
        }
        const auto& lines = m_log_buffer.lines();
        std::string info = std::to_string(lines.size()) + " lines";
        if (m_log_buffer.discarded())
        {
            info += " | " + std::to_string(m_log_buffer.discarded()) +
                    " older lines on disk";
        }
        clipped_text(info, x + 260, y + 7, width - 265, 24, 16, muted);
        if (accept_ui_input && !IsMouseButtonDown(MOUSE_BUTTON_LEFT))
        {
            m_log_drag = e_scroll_axis::none;
        }
        y += 40;
        height -= 40;
        constexpr int line_height = 17;
        constexpr int bar = 14;
        const int text_width = width - bar - 12;
        const int count = std::max(1, (height - bar - 10) / line_height);
        const int total = static_cast<int>(lines.size());
        const int bottom = std::max(0, total - count);
        const int max_x = std::max(0, m_log_buffer.width() - text_width);
        m_log_top = m_log_follow ? bottom : std::clamp(m_log_top, 0, bottom);
        m_log_x = std::clamp(m_log_x, 0, max_x);
        const Rectangle area{fx, static_cast<float>(y), static_cast<float>(width), static_cast<float>(height)};
        if (accept_ui_input && CheckCollisionPointRec(ui_mouse(), area))
        {
            const auto wheel = GetMouseWheelMoveV();
            const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            int next = m_log_top;
            if (shift)
            {
                m_log_x -= static_cast<int>(std::lround(wheel.y * 80.0f));
            }
            else
            {
                next -= static_cast<int>(std::lround(wheel.y * 3.0f));
            }
            m_log_x -= static_cast<int>(std::lround(wheel.x * 80.0f));
            if (IsKeyPressed(KEY_UP)) { --next; }
            if (IsKeyPressed(KEY_DOWN)) { ++next; }
            if (IsKeyPressed(KEY_PAGE_UP)) { next -= count; }
            if (IsKeyPressed(KEY_PAGE_DOWN)) { next += count; }
            if (IsKeyPressed(KEY_HOME)) { next = 0; }
            if (IsKeyPressed(KEY_END)) { next = bottom; m_log_follow = true; }
            if (IsKeyPressed(KEY_LEFT)) { m_log_x -= 80; }
            if (IsKeyPressed(KEY_RIGHT)) { m_log_x += 80; }
            if (next != m_log_top)
            {
                m_log_top = std::clamp(next, 0, bottom);
                m_log_follow = m_log_top == bottom;
            }
            m_log_x = std::clamp(m_log_x, 0, max_x);
        }
        ui_rectangle(x, y, width, height, panel);
        log_scrollbar({static_cast<float>(x + width - bar), static_cast<float>(y),
                       static_cast<float>(bar), static_cast<float>(height - bar)},
                      total, count, m_log_top, e_scroll_axis::vertical);
        log_scrollbar({fx, static_cast<float>(y + height - bar),
                       static_cast<float>(width - bar), static_cast<float>(bar)},
                      m_log_buffer.width(), text_width, m_log_x, e_scroll_axis::horizontal);
        ui_scissor(x + 6, y + 5, text_width, height - bar - 10);
        for (int i = m_log_top; i < std::min(total, m_log_top + count); ++i)
        {
            ui_draw_text(log_font, lines[static_cast<std::size_t>(i)].text.c_str(),
                       {static_cast<float>(x + 6 - m_log_x),
                        static_cast<float>(y + 5 + (i - m_log_top) * line_height)},
                       14.0f, 0.0f, muted);
        }
        EndScissorMode();
        if (lines.empty())
        {
            draw_text(m_log.empty() ? "Game output will appear here after launch." : "Waiting for output...",
                      x + 6, y + 5, 14, muted);
        }
    }
}
