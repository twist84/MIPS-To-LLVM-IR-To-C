#include "launcher_detail.h"
#include <cmath>

namespace launcher::app_detail
{
    using namespace launcher::ui_detail;

    void c_launcher::frame(bool interactive)
    {
        accept_ui_input = interactive;
        refresh_ui_metrics();
        hover_tip.begin_frame();
        const int width = ui_width();
        const int height = ui_height();
        const bool idle = !m_process.active();
        ClearBackground(background);
        draw_text("Native PS2 Launcher", 20, 18, 26, ink);
        draw_text("Native frontend  |  raylib / WebGPU", 20, 50, 16, muted);
        if (m_running)
        {
            const auto speed = m_output.session_status.speed(GetTime());
            const std::string stage = "Session: " + m_output.session_status.stage();
            const std::string detail = !speed.empty() ? "Guest speed: " + std::string(speed) :
                !m_output.session_status.detail().empty() ? m_output.session_status.detail() : "Guest speed: awaiting sample";
            clipped_text(stage, 510, 20, width - 530, 24, 18, ink);
            clipped_text(detail, 510, 48, width - 530, 22, 16, muted);
        }
        constexpr const char* tabs[] = {"Game", "Game view", "Patches", "Performance",
                                         "Runtime", "Diagnostics", "Direct", "Output"};
        constexpr const char* tab_help[] = {"Disc, runtime paths and presentation settings.",
            "Embedded game viewport.", "Select and control compatible PNACH patch groups.",
            "Execution speed, discovery and idle polling.", "Unpatched session and runtime options.",
            "Optional traces, verification and capture.", "Invoke individual tools with literal arguments.",
            "Session output and diagnostics."};
        constexpr e_launcher_tab tab_ids[] = {e_launcher_tab::game, e_launcher_tab::game_view,
            e_launcher_tab::patches, e_launcher_tab::performance, e_launcher_tab::runtime,
            e_launcher_tab::diagnostics, e_launcher_tab::direct, e_launcher_tab::output};
        const float tab_width = static_cast<float>(width - 40) / 8.0f;
        for (int i = 0; i < 8; ++i)
        {
            if (button({20.0f + static_cast<float>(i) * tab_width, 78, tab_width - 8.0f, 33},
                       tabs[i], true, m_tab == tab_ids[i], tab_help[i]))
            {
                hover_tip.reset();
                m_tab = tab_ids[i];
                m_focus = -1;
                if (m_tab == e_launcher_tab::direct && idle && m_direct.structured &&
                    m_direct.options[static_cast<std::size_t>(m_direct.tool)].empty())
                {
                    request_direct(e_direct_request::options);
                }
            }
        }

        const int footer = height - 52;
        if (m_tab == e_launcher_tab::game)
        {
            draw_game(width, idle);
        }
        else if (m_tab == e_launcher_tab::game_view)
        {
            draw_game_view(width, footer);
        }
        else if (m_tab == e_launcher_tab::patches)
        {
            draw_patches(width, footer, idle);
        }
        else if (m_tab == e_launcher_tab::performance)
        {
            draw_performance(idle);
        }
        else if (m_tab == e_launcher_tab::runtime || m_tab == e_launcher_tab::diagnostics)
        {
            draw_runtime_options(width, footer, idle, m_tab == e_launcher_tab::runtime ? 0 : 1);
        }
        else if (m_tab == e_launcher_tab::direct)
        {
            draw_direct(width, footer, idle && !m_process.active());
        }
        else
        {
            draw_log(20, 125, width - 40, footer - 136);
        }
        ui_rectangle(0, footer - 5, width, 57, background);
        const bool ready_to_launch = !m_process.active();
        if (button({20, static_cast<float>(footer), 126, 34}, ready_to_launch ? "Launch" : "Close game",
                   ready_to_launch || (m_running && m_session_embedded && m_viewport.connected()), false,
                   ready_to_launch ? "Start the selected session or Direct invocation." : "Request a graceful close of the embedded game."))
        {
            if (ready_to_launch)
            {
                m_launch_requested = true;
            }
            else
            {
                request_exit();
            }
        }
        const Rectangle force_rect{154, static_cast<float>(footer), 126, 34};
        button(force_rect, "Hold to stop", !idle, false, "Hold for two seconds to forcibly terminate the session and its child processes.");
        if (interactive && !idle && CheckCollisionPointRec(ui_mouse(), force_rect) &&
            IsMouseButtonDown(MOUSE_BUTTON_LEFT))
        {
            if (m_force_start < 0.0)
            {
                m_force_start = GetTime();
            }
            const double elapsed = GetTime() - m_force_start;
            ui_rectangle(155, footer + 30, static_cast<int>(124.0 * std::min(1.0, elapsed / 2.0)),
                          3, accent);
            if (elapsed >= 2.0)
            {
                m_process.terminate();
                m_force_start = -1.0;
            }
        }
        else
        {
            m_force_start = -1.0;
        }
        if (button({288, static_cast<float>(footer), 126, 34}, "Save settings", idle, false, "Save native launcher settings without changing the Python settings file."))
        {
            m_status = save_settings() ? "Settings saved." : "Could not save settings.";
        }
        clipped_text(m_status, 426, footer + 8, width - 446, 25, 16, ink);
        draw_tip(width, height);
        accept_ui_input = true;
    }

    void c_launcher::draw_game(int width, bool idle)
    {
        draw_text("Game and runtime paths", 20, 125, 22, ink);
        const int input_width = width - 330;
        path_edit("Disc directory", m_disc, 0, 163, input_width, idle, true);
        path_edit("PNACH directory", m_patch, 1, 203, input_width, idle, true);
        path_edit("Native runner", m_runner, 2, 243, input_width, idle, false);
        path_edit("ORC bridge", m_bridge, 3, 283, input_width, idle, false);
        path_edit("Memory card", m_card, 4, 323, input_width, idle, false);
        draw_text("Presentation", 20, 376, 22, ink);
        const bool live_presentation = idle || (m_running && m_session_graphical);
        const char* aspects[] = {"4:3", "16:9", "21:9", "32:9", "native", "1:1"};
        for (int i = 0; i < 6; ++i)
        {
            if (button({20.0f + static_cast<float>(i * 93), 413, 85, 33},
                       aspects[i], live_presentation, m_aspect == aspects[i],
                       "Choose the display aspect ratio. This changes presentation, not the guest camera."))
            {
                m_aspect = aspects[i];
            }
        }
        if (button({20, 456, 140, 34}, ("Scale " + std::to_string(m_scale) + "x").c_str(), idle, false,
                   "Cycle the internal rendering scale from 1x to 4x. Higher scales increase GPU work."))
        {
            m_scale = m_scale % 4 + 1;
        }
        if (button({168, 456, 170, 34}, m_upscale ? "Scale2x: On" : "Scale2x: Off", idle, false,
                   "Enable or disable Scale2x texture upscaling on the next launch."))
        {
            m_upscale = !m_upscale;
        }
        constexpr const char* modes[] = {"Auto", "Off", "Weave TFF", "Weave BFF", "Bob TFF",
            "Bob BFF", "Blend TFF", "Blend BFF", "Adaptive TFF", "Adaptive BFF"};
        if (button({346, 456, 230, 34}, (std::string("Deinterlace: ") + modes[m_deinterlace]).c_str(), live_presentation, false,
                   "Cycle the deinterlacing method. TFF and BFF select field order. Can change during graphical sessions."))
        {
            m_deinterlace = (m_deinterlace + 1) % 10;
        }
        if (button({20, 510, 220, 34}, "Import Python settings", idle, false, "Copy supported settings from the Python launcher. Its JSON is not modified."))
        {
            import_settings();
        }
        if (button({248, 510, 240, 34}, m_embed ? "Embedded game: On" : "Embedded game: Off", idle, false,
                   "Host the game in the Game view tab rather than in a separate window."))
        {
            m_embed = !m_embed;
        }
        if (button({496, 510, 135, 34}, ("Profile " + std::to_string(m_native_profile)).c_str(),
                   idle, false, "Native LLVM optimisation profile 0-5. Each profile has its own authenticated cache."))
        {
            m_native_profile = (m_native_profile + 1) % 6;
        }
        draw_text("Import copies supported settings only; the original JSON is not modified.", 20, 554, 16, muted);
        if (!m_migration_note.empty())
        {
            clipped_text(m_migration_note, 20, 580, width - 40, 25, 16, muted);
        }
    }

    void c_launcher::path_edit(const char* label, std::string& value, int id, int y, int width,
                   bool idle, bool directory)
    {
        constexpr const char* path_help[] = {
            "Extracted PS2 disc directory containing SYSTEM.CNF and the boot ELF.",
            "Directory containing PNACH patch files.",
            "Native EE game runner executable.",
            "Native LLVM ORC JIT bridge library.",
            "Optional memory card image used by the session."};
        edit(label, value, id, y, width, idle, 170, path_help[id]);
        if (button({static_cast<float>(198 + width), static_cast<float>(y), 112, 29},
                   "Browse...", idle, false, directory ? "Choose a directory." : "Choose a file."))
        {
            if (const auto result = launcher::browse_path(GetWindowHandle(), directory, value))
            {
                value = *result;
            }
            m_focus = -1;
        }
    }

    void c_launcher::draw_game_view(int width, int footer)
    {
        if (button({20, 125, 150, 32}, m_viewport.fullscreen() ? "Restore window" : "Fullscreen",
                   m_running && m_session_embedded && m_viewport.connected(), false,
                   "Toggle fullscreen for the embedded game. F11 is the keyboard shortcut."))
        {
            m_fullscreen_requested = true;
        }
        draw_text("F11 toggles fullscreen while the game or launcher has focus.", 184, 133, 16, muted);
        ui_rectangle(20, 168, width - 40, std::max(1, footer - 184), BLACK);
        if (!m_running || !m_session_embedded)
        {
            draw_text(m_running ? "Game runs in a separate window." : "Launch a game to begin.",
                      40, 188, 18, muted);
        }
    }

    void c_launcher::draw_performance(bool idle)
    {
        draw_text("Execution controls", 20, 125, 22, ink);
        const int speeds[] = {50, 100, 150, 200, 0};
        for (int i = 0; i < 5; ++i)
        {
            const auto label = speeds[i] == 0 ? std::string("Unlimited") : std::to_string(speeds[i]) + "%";
            if (button({20.0f + static_cast<float>(i * 122), 164, 114, 34},
                       label.c_str(), idle, m_speed == speeds[i], "Set the unpatched guest speed limit; Unlimited removes the limiter."))
            {
                m_speed = speeds[i];
            }
        }
        draw_text("Speed applies to unpatched replay. Hybrid JIT retains its authenticated unlimited mode.",
                  20, 210, 16, muted);
        draw_text("Ordinary JIT discovery budget", 20, 257, 18, ink);
        if (button({20, 290, 45, 34}, "-", idle, false, "Reduce the ordinary discovery budget by eight. Zero disables ordinary discovery."))
        {
            m_discovery = std::max(0, m_discovery - 8);
        }
        draw_text(std::to_string(m_discovery).c_str(), 84, 297, 20, ink);
        if (button({150, 290, 45, 34}, "+", idle, false, "Increase the ordinary discovery budget by eight."))
        {
            m_discovery = std::min(128, m_discovery + 8);
        }
        if (button({203, 290, 90, 34}, "Maximum", idle, false, "Set the ordinary discovery budget to 128."))
        {
            m_discovery = 128;
        }
        if (button({20, 346, 345, 34},
                   m_idle_skip ? "Accelerate AOT polling: On" : "Accelerate AOT polling: Off", idle, false,
                   "Skip supported idle polling loops in authenticated AOT sessions."))
        {
            m_idle_skip = !m_idle_skip;
        }
        draw_text("Scheduled patch toggles (comma-separated VBlank fields)", 20, 405, 16, muted);
        edit("Executable toggle fields", m_runtime_options.at("hybrid_toggle"), 200, 438,
             ui_width() - 280, idle, 240, "Comma-separated VBlank fields for executable patch toggles; strictly increasing, 2 or greater.");
        edit("RAM toggle fields", m_runtime_options.at("hybrid_data_toggle"), 201, 478,
             ui_width() - 280, idle, 240, "Comma-separated VBlank fields for RAM patch toggles; strictly increasing, 2 or greater.");
        draw_text("Scheduled toggles require an eligible selection and zero discovery.",
                  20, 524, 16, muted);
    }

    bool c_launcher::runtime_enabled(const char* key) const
    {
        return m_runtime_options.at(key) == "1";
    }

    void c_launcher::set_session_limits(const std::string& mode)
    {
        const std::string limit = mode == "Quick probe" ? "100000" :
            mode == "Matched neutral/Cross" ? "6000000" :
            mode == "Full replay" ? "4294967295" : "";
        m_runtime_options.at("numeric_max_expansion_dispatches") = limit;
        m_runtime_options.at("numeric_max_replay_dispatches") = limit;
        m_runtime_options.at("numeric_boot_timeout_seconds") =
            mode == "Quick probe" ? "120" : mode == "Matched neutral/Cross" ? "600" :
            mode == "Full replay" ? "86400" : "";
    }

    void c_launcher::draw_runtime_options(int width, int footer, bool idle, int page)
    {
        draw_text(page == 0 ? "Session and runtime" : "Diagnostics and capture", 20, 125, 22, ink);
        draw_text("Unpatched sessions only. Patched launches retain their authenticated runtime settings.",
                  20, 157, 16, muted);
        auto& scroll = m_runtime_scroll[static_cast<std::size_t>(page)];
        int count = 0;
        for (const auto& option : launcher::runtime_options)
        {
            if (option.page == page)
            {
                ++count;
            }
        }
        const int top = 195;
        const int visible = std::max(1, (footer - top - 6) / 38);
        const int maximum = std::max(0, count - visible);
        if (accept_ui_input && CheckCollisionPointRec(ui_mouse(),
            {20, static_cast<float>(top), static_cast<float>(width - 40), static_cast<float>(footer - top)}))
        {
            const int wheel = static_cast<int>(GetMouseWheelMove());
            if (wheel)
            {
                scroll -= wheel;
                m_focus = -1;
            }
        }
        if (button({static_cast<float>(width - 112), 125, 40, 30}, "-", scroll > 0))
        {
            --scroll;
            m_focus = -1;
        }
        if (button({static_cast<float>(width - 64), 125, 40, 30}, "+", scroll < maximum))
        {
            ++scroll;
            m_focus = -1;
        }
        scroll = std::clamp(scroll, 0, maximum);
        const auto position = std::to_string(scroll + 1) + "-" +
            std::to_string(std::min(count, scroll + visible)) + " / " + std::to_string(count);
        draw_text(position.c_str(), width - 250, 132, 16, muted);
        int index = 0;
        int id = 300;
        for (const auto& option : launcher::runtime_options)
        {
            ++id;
            if (option.page != page)
            {
                continue;
            }
            const int row = index++ - scroll;
            if (row < 0 || row >= visible)
            {
                continue;
            }
            const int y = top + row * 38;
            auto& value = m_runtime_options.at(option.key);
            offer_tip({20, static_cast<float>(y), static_cast<float>(width - 40), 29},
                      option.key, option.help);
            const auto kind = option.kind;
            using enum launcher::e_runtime_option;
            if (kind == toggle || kind == session || kind == pad)
            {
                clipped_text(option.label, 20, y + 7, 244, 24, 16, muted);
                const auto label = kind == toggle ? std::string(value == "1" ? "On" : "Off") : value;
                if (button({270, static_cast<float>(y), 250, 29}, label.c_str(), idle,
                           kind == toggle && value == "1"))
                {
                    if (kind == toggle)
                    {
                        value = value == "1" ? "0" : "1";
                    }
                    else if (kind == session)
                    {
                        cycle_option(value, launcher::session_modes);
                        set_session_limits(value);
                    }
                    else
                    {
                        cycle_option(value, launcher::pad_modes);
                    }
                }
            }
            else
            {
                const bool path = kind == directory || kind == file || kind == either;
                const int buttons = kind == either ? 200 : path ? 100 : 0;
                const int input_width = width - 290 - buttons;
                edit(option.label, value, id, y, input_width, idle, 250);
                if (path)
                {
                    const float x = static_cast<float>(270 + input_width);
                    if (button({x + 4, static_cast<float>(y), 94, 29},
                               kind == either ? "Folder" : "Browse", idle))
                    {
                        if (const auto selected = launcher::browse_path(GetWindowHandle(), kind != file, value))
                        {
                            value = *selected;
                        }
                        m_focus = -1;
                    }
                    if (kind == either && button({x + 104, static_cast<float>(y), 94, 29}, "File", idle))
                    {
                        if (const auto selected = launcher::browse_path(GetWindowHandle(), false, value))
                        {
                            value = *selected;
                        }
                        m_focus = -1;
                    }
                }
            }
        }
    }

    void c_launcher::edit(const char* label, std::string& value, int id, int y, int width, bool enabled,
              int label_width, std::string_view help)
    {
        clipped_text(label, 20, y + 7, label_width - 8, 24, 16, muted);
        const Rectangle rect{static_cast<float>(20 + label_width), static_cast<float>(y),
                             static_cast<float>(width), 29};
        offer_tip({20, static_cast<float>(y), static_cast<float>(label_width + width), 29},
                  label, help);
        const bool hover = CheckCollisionPointRec(ui_mouse(), rect);
        const int text_x = 28 + label_width;
        const int text_width = std::max(1, width - 16);
        const auto measure = [&](std::size_t first, std::size_t last)
        {
            if (first >= last)
            {
                return 0.0f;
            }
            return MeasureTextEx(ui_font, value.substr(first, last - first).c_str(),
                                 16.0f, 0.0f).x;
        };
        const auto hit = [&]()
        {
            const float x = ui_mouse().x - static_cast<float>(text_x);
            std::size_t position = m_edit_offset;
            for (; position < value.size();)
            {
                const auto next = launcher::utf8_next(value, position);
                if (x < (measure(m_edit_offset, position) + measure(m_edit_offset, next)) * 0.5f)
                {
                    break;
                }
                position = next;
            }
            return position;
        };
        if (accept_ui_input && enabled && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            if (hover)
            {
                if (m_focus != id)
                {
                    m_edit_offset = 0;
                    m_focus = id;
                    m_editor.move(value, 0);
                }
                m_editor.move(value, hit(), IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
                m_edit_drag = true;
            }
            else if (m_focus == id)
            {
                m_focus = -1;
                m_edit_drag = false;
            }
        }
        ui_rectangle_rec(rect, panel);
        const bool focused = enabled && m_focus == id;
        ui_rectangle_lines_ex(rect, 1, focused ? accent : border);
        if (focused)
        {
            m_editor.clamp(value);
            m_edit_offset = launcher::utf8_boundary(value, m_edit_offset);
            if (accept_ui_input)
            {
                const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
                const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
                if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT))
                {
                    m_edit_drag = false;
                }
                else if (m_edit_drag)
                {
                    m_editor.move(value, hit(), true);
                }
                if (ctrl && IsKeyPressed(KEY_A))
                {
                    m_editor.select_all(value);
                }
                if (ctrl && (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_X)) &&
                    m_editor.first() != m_editor.last())
                {
                    SetClipboardText(value.substr(m_editor.first(),
                        m_editor.last() - m_editor.first()).c_str());
                    if (IsKeyPressed(KEY_X))
                    {
                        m_editor.replace(value, {});
                    }
                }
                if (ctrl && IsKeyPressed(KEY_V))
                {
                    if (const char* clipboard = GetClipboardText())
                    {
                        m_editor.replace(value, clipboard);
                    }
                }
                if (IsKeyPressed(KEY_LEFT) || IsKeyPressedRepeat(KEY_LEFT))
                {
                    m_editor.horizontal(value, false, shift);
                }
                if (IsKeyPressed(KEY_RIGHT) || IsKeyPressedRepeat(KEY_RIGHT))
                {
                    m_editor.horizontal(value, true, shift);
                }
                if (IsKeyPressed(KEY_HOME))
                {
                    m_editor.move(value, 0, shift);
                }
                if (IsKeyPressed(KEY_END))
                {
                    m_editor.move(value, value.size(), shift);
                }
                if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE))
                {
                    m_editor.erase(value, false);
                }
                if (IsKeyPressed(KEY_DELETE) || IsKeyPressedRepeat(KEY_DELETE))
                {
                    m_editor.erase(value, true);
                }
                for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed())
                {
                    if (!ctrl && ch >= 32 && ch != 127)
                    {
                        int count = 0;
                        const char* bytes = CodepointToUTF8(ch, &count);
                        m_editor.replace(value, std::string_view(bytes, static_cast<std::size_t>(count)));
                    }
                }
                if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_ENTER))
                {
                    m_focus = -1;
                    m_edit_drag = false;
                }
            }
            m_edit_offset = std::min(m_edit_offset, m_editor.caret());
            for (; m_edit_offset < m_editor.caret() &&
                 measure(m_edit_offset, m_editor.caret()) > static_cast<float>(text_width - 2);)
            {
                m_edit_offset = launcher::utf8_next(value, m_edit_offset);
            }
            ui_scissor(text_x, y + 3, text_width, 23);
            const int left = static_cast<int>(measure(m_edit_offset, m_editor.first()));
            const int right = static_cast<int>(measure(m_edit_offset, m_editor.last()));
            if (right > left)
            {
                ui_rectangle(text_x + left, y + 4, right - left, 21, accent);
            }
            draw_text(value.substr(m_edit_offset).c_str(), text_x, y + 7, 16, ink);
            if (std::fmod(GetTime(), 1.0) < 0.65)
            {
                const int caret = text_x + static_cast<int>(measure(m_edit_offset, m_editor.caret()));
                ui_line(caret, y + 4, caret, y + 25, ink);
            }
            EndScissorMode();
        }
        else
        {
            clipped_text(value, text_x, y + 7, text_width, 20, 16, ink);
        }
    }
}
