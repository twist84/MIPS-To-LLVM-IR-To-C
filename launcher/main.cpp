#define CloseWindow mips_raylib_close_window
#include <raylib.h>
#undef CloseWindow

#include "process_win32.h"
#include "protocol.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    constexpr Color background{20, 24, 30, 255};
    constexpr Color panel{30, 36, 44, 255};
    constexpr Color border{65, 74, 86, 255};
    constexpr Color ink{232, 237, 243, 255};
    constexpr Color muted{160, 173, 189, 255};
    constexpr Color accent{65, 132, 224, 255};

    void clipped_text(const std::string& text, int x, int y, int width, int height,
                      int size, Color color)
    {
        if (width <= 0 || height <= 0)
        {
            return;
        }
        BeginScissorMode(x, y, width, height);
        DrawText(text.c_str(), x, y, size, color);
        EndScissorMode();
    }

    bool button(Rectangle rect, const char* text, bool enabled = true, bool selected = false)
    {
        const bool hover = enabled && CheckCollisionPointRec(GetMousePosition(), rect);
        DrawRectangleRec(rect, selected || hover ? accent : panel);
        DrawRectangleLinesEx(rect, 1.0f, border);
        clipped_text(text, static_cast<int>(rect.x) + 8, static_cast<int>(rect.y) + 7,
                     static_cast<int>(rect.width) - 16, static_cast<int>(rect.height) - 8,
                     16, enabled ? ink : muted);
        return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    }

    class c_launcher
    {
    public:
        c_launcher()
        {
            std::filesystem::create_directories(m_session_dir);
        }

        void frame()
        {
            if (const auto code = m_process.poll())
            {
                if (m_refreshing)
                {
                    std::ifstream input(m_catalogue_path);
                    const auto result = *code == 0 ? launcher::parse_catalogue(input) : std::nullopt;
                    m_catalogue = result.value_or(launcher::s_catalogue{});
                    m_selected = -1;
                    m_status = result ? "Patch catalogue ready." : "Catalogue refused; see log.";
                    if (result)
                    {
                        m_tail.clear();
                    }
                    m_refreshing = false;
                }
                else
                {
                    m_status = "Session exited: " + std::to_string(*code);
                }
            }
            const int width = GetScreenWidth();
            const int height = GetScreenHeight();
            const bool idle = !m_process.active();
            ClearBackground(background);
            DrawText("Native PS2 Launcher", 20, 18, 26, ink);
            DrawText("Raylib preview  |  separate game window", 20, 50, 16, muted);
            const int input_width = width - 220;
            edit("Python", m_python, 0, 82, input_width, idle);
            edit("Disc directory", m_disc, 1, 116, input_width, idle);
            edit("PNACH directory", m_patch, 2, 150, input_width, idle);
            edit("Native runner", m_runner, 3, 184, input_width, idle);
            edit("ORC bridge", m_bridge, 4, 218, input_width, idle);
            edit("Memory card", m_card, 5, 252, input_width, idle);
            const int y = 294;
            const char* aspects[] = {"4:3", "16:9", "21:9", "32:9", "native", "1:1"};
            for (int i = 0; i < 6; ++i)
            {
                if (button({20.0f + static_cast<float>(i * 73), static_cast<float>(y), 69, 31},
                           aspects[i], idle, m_aspect == aspects[i]))
                {
                    m_aspect = aspects[i];
                }
            }
            if (button({472, static_cast<float>(y), 112, 31},
                       ("Scale " + std::to_string(m_scale) + "x").c_str(), idle))
            {
                m_scale = m_scale % 4 + 1;
            }
            if (button({592, static_cast<float>(y), 154, 31},
                       m_upscale ? "Scale2x: On" : "Scale2x: Off", idle))
            {
                m_upscale = !m_upscale;
            }
            if (button({754, static_cast<float>(y), 184, 31},
                       m_deinterlace ? "Deinterlace: Off" : "Deinterlace: Auto", idle))
            {
                m_deinterlace = !m_deinterlace;
            }
            if (button({20, 337, 155, 31}, "Refresh patches", idle))
            {
                refresh();
            }
            if (button({183, 337, 150, 31}, "Unpatched", idle, m_selected < 0))
            {
                m_selected = -1;
            }
            DrawText("Hybrid JIT: select one patch group", 348, 345, 16, muted);
            const int table_top = 380;
            const int table_height = std::max(110, height - table_top - 230);
            const int visible = std::max(1, (table_height - 30) / 25);
            const int group_count = static_cast<int>(m_catalogue.groups.size());
            const int max_scroll = std::max(0, group_count - visible);
            if (CheckCollisionPointRec(GetMousePosition(),
                {20, static_cast<float>(table_top), static_cast<float>(width - 40), static_cast<float>(table_height)}))
            {
                m_scroll -= static_cast<int>(GetMouseWheelMove());
            }
            m_scroll = std::clamp(m_scroll, 0, max_scroll);
            DrawRectangle(20, table_top, width - 40, table_height, panel);
            DrawText("Group", 28, table_top + 6, 16, muted);
            DrawText("Kind / writes", 365, table_top + 6, 16, muted);
            DrawText("Aspect", 510, table_top + 6, 16, muted);
            DrawText("Description", 590, table_top + 6, 16, muted);
            for (int i = m_scroll; i < std::min(group_count, m_scroll + visible); ++i)
            {
                const auto& group = m_catalogue.groups[static_cast<std::size_t>(i)];
                const int row_y = table_top + 28 + (i - m_scroll) * 25;
                const Rectangle rect{20, static_cast<float>(row_y), static_cast<float>(width - 40), 25};
                const bool supported = group.kind == "mixed" || group.kind == "executable" || group.kind == "ram";
                const bool hover = CheckCollisionPointRec(GetMousePosition(), rect);
                if (m_selected == i || (hover && supported && idle))
                {
                    DrawRectangleRec(rect, accent);
                }
                else if (i % 2)
                {
                    DrawRectangleRec(rect, background);
                }
                const Color color = supported ? ink : muted;
                clipped_text(group.name, 28, row_y + 4, 329, 21, 15, color);
                clipped_text(group.kind + " / " + std::to_string(group.writes), 365, row_y + 4, 140, 21, 15, color);
                clipped_text(group.aspect, 510, row_y + 4, 75, 21, 15, color);
                clipped_text(group.description, 590, row_y + 4, width - 615, 21, 15, color);
                if (hover && supported && idle && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                {
                    m_selected = i;
                    if (!group.aspect.empty())
                    {
                        m_aspect = group.aspect;
                    }
                }
            }
            const int bottom = table_top + table_height + 10;
            if (button({20, static_cast<float>(bottom), 140, 32}, "Launch", idle))
            {
                launch();
            }
            if (button({168, static_cast<float>(bottom), 140, 32}, "Force stop", !idle))
            {
                m_process.terminate();
            }
            clipped_text(m_status, 320, bottom + 8, width - 340, 24, 16, ink);
            draw_log(20, bottom + 44, width - 40, height - bottom - 64);
        }

        bool active() const
        {
            return m_process.active();
        }

        void request_exit()
        {
            m_status = "Close the game window or explicitly Force stop before exiting.";
        }

    private:
        void edit(const char* label, std::string& value, int id, int y, int width, bool enabled)
        {
            DrawText(label, 20, y + 7, 16, muted);
            const Rectangle rect{190, static_cast<float>(y), static_cast<float>(width), 29};
            const bool hover = CheckCollisionPointRec(GetMousePosition(), rect);
            if (enabled && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                if (hover)
                {
                    m_focus = id;
                }
                else if (m_focus == id)
                {
                    m_focus = -1;
                }
            }
            DrawRectangleRec(rect, panel);
            DrawRectangleLinesEx(rect, 1, m_focus == id ? accent : border);
            if (enabled && m_focus == id)
            {
                if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_V))
                {
                    const char* clipboard = GetClipboardText();
                    if (clipboard)
                    {
                        const std::string pasted(clipboard);
                        if (pasted.find_first_of("\r\n\t") == std::string::npos &&
                            pasted.size() <= 8192 && value.size() <= 8192 - pasted.size())
                        {
                            value += pasted;
                        }
                    }
                }
                if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_A))
                {
                    // Append-only field for the first stage: Ctrl+A clears
                    // the value so paths can be replaced directly.
                    value.clear();
                }
                if (IsKeyPressed(KEY_BACKSPACE) && !value.empty())
                {
                    auto position = value.size() - 1;
                    while (position > 0 && (static_cast<unsigned char>(value[position]) & 0xc0u) == 0x80u)
                    {
                        --position;
                    }
                    value.erase(position);
                }
                for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed())
                {
                    if (ch >= 32 && ch != 127 && value.size() < 8192)
                    {
                        int count = 0;
                        const char* bytes = CodepointToUTF8(ch, &count);
                        value.append(bytes, static_cast<std::size_t>(count));
                    }
                }
            }
            clipped_text(value, 198, y + 7, width - 16, 20, 16, ink);
        }

        std::vector<std::string> command(const char* action) const
        {
            return {m_python, "-u", "tools_r5900/native_launcher_backend.py", action,
                    "--disc-folder", m_disc, "--patch-dir", m_patch};
        }

        void refresh()
        {
            m_catalogue = {};
            m_selected = -1;
            m_scroll = 0;
            m_catalogue_disc = m_disc;
            m_catalogue_patch = m_patch;
            m_log = m_catalogue_path;
            m_refreshing = m_process.start(command("catalogue"), m_log, m_status);
            if (m_refreshing)
            {
                m_status = "Inspecting PNACH...";
            }
        }

        void launch()
        {
            if (m_selected >= 0 && !m_catalogue.groups[static_cast<std::size_t>(m_selected)].aspect.empty())
            {
                m_aspect = m_catalogue.groups[static_cast<std::size_t>(m_selected)].aspect;
            }
            auto args = command("launch");
            args.insert(args.end(), {"--aspect", m_aspect, "--scale", std::to_string(m_scale),
                                     "--texture-upscale", m_upscale ? "2" : "0",
                                     "--deinterlace", m_deinterlace ? "1" : "0"});
            if (!m_card.empty())
            {
                args.insert(args.end(), {"--memcard", m_card});
            }
            if (m_selected >= 0)
            {
                if (m_disc != m_catalogue_disc || m_patch != m_catalogue_patch)
                {
                    m_status = "Disc or PNACH directory changed; refresh patches.";
                    return;
                }
                const auto& group = m_catalogue.groups[static_cast<std::size_t>(m_selected)];
                args.insert(args.end(), {"--catalogue-key", m_catalogue.key,
                    "--group=" + group.name, "--runner", m_runner, "--bridge", m_bridge});
            }
            m_log = m_session_dir / "session.log";
            if (m_process.start(args, m_log, m_status))
            {
                m_status = "Session running; see live log.";
            }
        }

        void draw_log(int x, int y, int width, int height)
        {
            if (height < 20)
            {
                return;
            }
            DrawRectangle(x, y, width, height, panel);
            if (GetTime() >= m_next_log)
            {
                m_next_log = GetTime() + 0.25;
                std::ifstream stream(m_log, std::ios::binary);
                m_tail.clear();
                if (stream)
                {
                    stream.seekg(0, std::ios::end);
                    const auto end = stream.tellg();
                    const auto offset = end > std::streamoff(16384) ? end - std::streamoff(16384) : std::streampos(0);
                    stream.seekg(offset);
                    for (std::string line; std::getline(stream, line);)
                    {
                        if (!line.empty() && line.back() == '\r')
                        {
                            line.pop_back();
                        }
                        m_tail.push_back(std::move(line));
                    }
                }
            }
            const int count = std::max(0, (height - 10) / 17);
            const int start = std::max(0, static_cast<int>(m_tail.size()) - count);
            for (int i = start; i < static_cast<int>(m_tail.size()); ++i)
            {
                clipped_text(m_tail[static_cast<std::size_t>(i)], x + 6, y + 5 + (i - start) * 17,
                             width - 12, 17, 14, muted);
            }
        }

        launcher::c_process m_process;
        launcher::s_catalogue m_catalogue;
        std::string m_python = "python.exe";
        std::string m_disc = "PS2_GAME";
        std::string m_patch = "runtime/patches";
        std::string m_runner = std::filesystem::exists("build/ee_game_runner.exe") ?
            "build/ee_game_runner.exe" : "build/Release/ee_game_runner.exe";
        std::string m_bridge = "build-ee-orc/ee_orc/ee_orc_native.dll";
        std::string m_card;
        std::string m_aspect = "4:3";
        std::string m_status = "Refresh patches or launch unpatched.";
        std::string m_catalogue_disc, m_catalogue_patch;
        const std::filesystem::path m_session_dir = std::filesystem::path("runtime/raylib-launcher") /
            std::to_string(launcher::process_id());
        const std::filesystem::path m_catalogue_path = m_session_dir / "catalogue.log";
        std::filesystem::path m_log = m_session_dir / "session.log";
        std::vector<std::string> m_tail;
        double m_next_log{};
        int m_focus = -1;
        int m_selected = -1;
        int m_scroll{};
        int m_scale = 1;
        bool m_refreshing{};
        bool m_upscale{};
        bool m_deinterlace{};
    };
}

int main()
{
    if (!std::filesystem::is_regular_file("tools_r5900/native_launcher_backend.py"))
    {
        return 1; // Start from the repository root.
    }
    std::filesystem::create_directories("runtime");
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(1440, 900, "Native PS2 Launcher");
    SetWindowMinSize(1000, 760);
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    c_launcher app;
    for (;;)
    {
        if (WindowShouldClose())
        {
            if (!app.active())
            {
                break;
            }
            app.request_exit();
        }
        BeginDrawing();
        app.frame();
        EndDrawing();
    }
    mips_raylib_close_window();
    return 0;
}
