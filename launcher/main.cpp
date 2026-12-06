#define CloseWindow mips_raylib_close_window
#include <raylib.h>
#include <rlgl.h>
#undef CloseWindow

#include "process_win32.h"
#include "protocol.h"
#include "settings.h"
#include "viewport_win32.h"
#include "live_resize_win32.h"
#include "log_buffer.h"
#include "live_patch_control.h"
#include "runtime_settings.h"
#include "hover_tip.h"
#include "text_edit.h"
#include "session_status.h"
#include "direct_options.h"
#include "ui_metrics.h"
#ifdef MIPS_NATIVE_REPLAY_CLI
#include "native_replay.h"
#include "ps2_backend/direct.h"
#include <charconv>
#include <thread>
#endif

#include <algorithm>
#include <array>
#include <cmath>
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

    constexpr const char* direct_tools[] = {"Boot session", "Game runner (Python)", "Native runner"};
    constexpr const char* patch_modes[] = {"hybrid-jit", "sparse-aot", "authenticated", "optimized"};
    constexpr const char* patch_mode_labels[] = {"Hybrid JIT", "Sparse AOT", "Authenticated", "Optimized (retained)"};

    Font ui_font{};
    Font log_font{};

    Font load_system_font(const std::filesystem::path& directory,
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

    launcher::s_ui_metrics ui_metrics;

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
                      int size, Color color, bool monospace = false)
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

    bool accept_ui_input = true;
    launcher::c_hover_tip hover_tip;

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

    bool button(Rectangle rect, const char* text, bool enabled = true, bool selected = false,
                std::string_view help = {})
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

    class c_launcher
    {
    public:
        c_launcher() : m_viewport(GetWindowHandle())
        {
            std::filesystem::create_directories(m_session_dir);
            trace("Launcher started; viewport HWND=" + m_viewport.handle_string());
            if (std::filesystem::is_regular_file(m_settings_path))
            {
                std::ifstream stream(m_settings_path);
                if (const auto saved = launcher::read_settings(stream))
                {
                    apply_settings(*saved);
                    if (const auto placement = launcher::restore_window_settings(*saved))
                    {
                        if (!launcher::restore_window_placement(GetWindowHandle(), *placement))
                        {
                            trace("Saved window placement could not be restored.");
                        }
                    }
                }
                else
                {
                    m_status = "Invalid native settings; using defaults.";
                }
            }
            else if (std::filesystem::is_regular_file("runtime/ps2-launcher-settings.json"))
            {
                import_settings();
            }
            if (!m_importing && !m_saved_groups.empty())
            {
                refresh();
            }
        }

        ~c_launcher()
        {
            if (!m_importing)
            {
                save_settings();
            }
            trace("Launcher shutdown.");
        }

        void update()
        {
            if (const auto code = m_process.poll())
            {
                trace("Child process exited: " + std::to_string(*code));
                if (m_importing)
                {
                    m_importing = false;
                    std::ifstream input(m_import_path);
                    const auto imported = *code == 0 ? launcher::read_settings(input) : std::nullopt;
                    if (imported)
                    {
                        apply_settings(*imported);
                        m_status = save_settings() ? "Imported supported Python launcher settings." :
                            "Imported settings, but could not save them.";
                        if (!m_saved_groups.empty())
                        {
                            refresh();
                        }
                    }
                    else
                    {
                        open_log(m_import_path);
                        m_tab = 4;
                        m_status = "Settings import refused; see output.";
                    }
                }
                else if (m_direct_pending != 0)
                {
                    std::ifstream input(m_direct_path, std::ios::binary);
                    const auto result = *code == 0 ? launcher::parse_direct_transport(input) : std::nullopt;
                    if (result && m_direct_pending == 1)
                    {
                        m_direct_args[static_cast<std::size_t>(m_direct_tool)] = *result;
                        m_direct_scroll = 0;
                        m_direct_preview.clear();
                        m_status = "Direct defaults loaded.";
                    }
                    else if (result && m_direct_pending == 3)
                    {
                        if (const auto options = launcher::parse_direct_options(*result))
                        {
                            m_direct_options[static_cast<std::size_t>(m_direct_tool)] = *options;
                            m_status = "Structured Direct options loaded.";
                        }
                        else
                        {
                            m_status = "Invalid Direct option metadata; use Literal argv.";
                            m_direct_structured = false;
                        }
                    }
                    else if (result && m_direct_pending == 2 && result->size() == 1)
                    {
                        m_direct_preview = result->front();
                        m_direct_preview_key = direct_key();
                        m_direct_preview_offset = 0;
                        m_status = "Direct invocation ready to copy.";
                    }
                    else
                    {
                        open_log(m_direct_path);
                        m_tab = 4;
                        m_status = "Direct request refused; see Output.";
                        if (m_direct_pending == 3)
                        {
                            m_direct_structured = false;
                        }
                    }
                    m_direct_pending = 0;
                }
                else if (m_refreshing)
                {
                    std::ifstream input(m_catalogue_path);
                    const auto result = *code == 0 ? launcher::parse_catalogue(input) : std::nullopt;
                    m_catalogue = result.value_or(launcher::s_catalogue{});
                    m_selected = -1;
                    m_status = result ? "Patch catalogue ready." : "Catalogue refused; see log.";
                    if (result)
                    {
                        if (!m_saved_groups.empty())
                        {
                            if (verified_selection())
                            {
                                for (const auto& group : m_catalogue.groups)
                                {
                                    if (is_selected(group.name) && !group.aspect.empty())
                                    {
                                        m_aspect = group.aspect;
                                    }
                                }
                            }
                            else
                            {
                                m_status = "Saved selection changed; reselect patches or choose Unpatched.";
                            }
                        }
                    }
                    if (!result)
                    {
                        open_log(m_catalogue_path);
                        m_tab = 4;
                    }
                    m_refreshing = false;
                }
                else
                {
                    m_running = false;
                    m_session_embedded = false;
                    m_session_graphical = false;
                    m_session_direct = false;
                    m_live.reset();
                    m_live_requested.clear();
                    m_viewport.reset();
                    m_status = "Session exited: " + std::to_string(*code);
                }
            }
            if (m_running)
            {
                if (m_session_graphical)
                {
                    update_presentation();
                }
                m_live.poll();
                if (!m_live_requested.empty())
                {
                    m_live.request(m_live_requested);
                    m_live_requested.clear();
                }
            }
            if (m_running && m_session_embedded)
            {
                const bool connected = m_viewport.connected();
                m_viewport.update(m_process, m_status);
                if (connected != m_viewport.connected())
                {
                    trace(m_viewport.connected() ? "Authenticated renderer child connected." :
                                                   "Renderer child disconnected.");
                }
            }
            if (m_fullscreen_requested)
            {
                m_fullscreen_requested = false;
                if (!m_viewport.request_fullscreen(m_process))
                {
                    m_status = "Fullscreen request is unavailable or pending.";
                }
            }
            if (m_direct_help_requested)
            {
                m_direct_help_requested = false;
                launch_direct(true);
            }
            if (m_launch_requested)
            {
                m_launch_requested = false;
                if (m_tab == 7)
                {
                    launch_direct(false);
                }
                else
                {
                    launch();
                }
            }
            update_log();
            layout_viewport();
        }

        void layout_viewport()
        {
            refresh_ui_metrics();
            const int width = ui_width(), height = ui_height();
            if (width <= 0 || height <= 0 || IsWindowMinimized())
            {
                return;
            }
            if (!m_viewport.layout(20, 168, width - 40, std::max(1, height - 236),
                                   width, height, m_running && m_session_embedded && m_tab == 1) &&
                m_running && m_session_embedded && !m_layout_failed)
            {
                trace("Viewport layout failed.");
                m_layout_failed = true;
                m_status = "Native viewport layout failed; see launcher.log.";
            }
        }

        void frame(bool interactive = true)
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
                const auto speed = m_session_status.speed(GetTime());
                const std::string stage = "Session: " + m_session_status.stage();
                const std::string detail = !speed.empty() ? "Guest speed: " + std::string(speed) :
                    !m_session_status.detail().empty() ? m_session_status.detail() : "Guest speed: awaiting sample";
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
            constexpr int tab_ids[] = {0, 1, 2, 3, 5, 6, 7, 4};
            const float tab_width = static_cast<float>(width - 40) / 8.0f;
            for (int i = 0; i < 8; ++i)
            {
                if (button({20.0f + static_cast<float>(i) * tab_width, 78, tab_width - 8.0f, 33},
                           tabs[i], true, m_tab == tab_ids[i], tab_help[i]))
                {
                    hover_tip.reset();
                    m_tab = tab_ids[i];
                    m_focus = -1;
                    if (m_tab == 7 && idle && m_direct_structured &&
                        m_direct_options[static_cast<std::size_t>(m_direct_tool)].empty())
                    {
                        request_direct(3);
                    }
                }
            }

            const int footer = height - 52;
            if (m_tab == 0)
            {
                draw_game(width, idle);
            }
            else if (m_tab == 1)
            {
                draw_game_view(width, footer);
            }
            else if (m_tab == 2)
            {
                draw_patches(width, footer, idle);
            }
            else if (m_tab == 3)
            {
                draw_performance(idle);
            }
            else if (m_tab == 5 || m_tab == 6)
            {
                draw_runtime_options(width, footer, idle, m_tab - 5);
            }
            else if (m_tab == 7)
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

        bool active() const
        {
            return m_process.active();
        }

        void request_exit()
        {
            if (m_running && m_session_embedded && m_viewport.request_close(m_process))
            {
                m_live.suspend();
                m_live_requested.clear();
                m_status = "Requested graceful game close.";
            }
            else
            {
                m_status = "Close the game window or hold Stop before exiting.";
            }
        }

    private:
        void trace(const std::string& message) const
        {
            std::ofstream stream(m_session_dir / "launcher.log", std::ios::app);
            stream << GetTime() << " " << message << '\n';
        }

        static bool supported(const launcher::s_patch_group& group)
        {
            return group.kind == "mixed" || group.kind == "executable" || group.kind == "ram";
        }

        bool is_selected(std::string_view name) const
        {
            return launcher::contains_name(m_saved_groups, name);
        }

        bool verified_selection() const
        {
            if (m_saved_key != m_catalogue.key || m_catalogue.key.empty())
            {
                return false;
            }
            for (const auto& name : m_saved_groups)
            {
                const auto found = std::find_if(m_catalogue.groups.begin(), m_catalogue.groups.end(),
                    [&](const auto& group) { return group.name == name; });
                if (found == m_catalogue.groups.end() || !supported(*found))
                {
                    return false;
                }
                for (const auto& other : found->incompatible)
                {
                    if (is_selected(other))
                    {
                        return false;
                    }
                }
            }
            return true;
        }

        std::string selection_error() const
        {
            if (m_saved_groups.empty())
            {
                return {};
            }
            if (!verified_selection())
            {
                return "Refresh and verify the saved patch selection before launch.";
            }
            bool executable = false, ram = false, mixed = false, boot = false;
            std::string aspect;
            for (const auto& group : m_catalogue.groups)
            {
                if (!is_selected(group.name))
                {
                    continue;
                }
                executable |= group.kind == "executable";
                ram |= group.kind == "ram";
                mixed |= group.kind == "mixed";
                boot |= group.boot && group.kind != "ram";
                if (!group.aspect.empty())
                {
                    if (!aspect.empty() && aspect != group.aspect)
                    {
                        return "Selected groups have conflicting aspect ratios.";
                    }
                    aspect = group.aspect;
                }
            }
            if (mixed && m_patch_mode != 0)
            {
                return "Mixed groups require Hybrid JIT.";
            }
            if (boot && m_patch_mode >= 2)
            {
                return "Boot patches require Hybrid JIT or Sparse AOT.";
            }
            if (m_patch_mode == 0 && !executable && !mixed)
            {
                return "RAM-only selection requires Authenticated.";
            }
            if (m_patch_mode == 1 && (!executable || ram || mixed))
            {
                return "Sparse AOT requires executable-only selection.";
            }
            if (m_patch_mode == 3 && (!executable || !ram || m_card.empty()))
            {
                return "Retained optimized mode requires executable and RAM groups and a memory card.";
            }
            return {};
        }

        bool live_eligible() const
        {
            if (m_saved_groups.empty() || m_patch_mode > 1 || m_discovery != 0 ||
                !m_runtime_options.at("hybrid_toggle").empty() || !m_runtime_options.at("hybrid_data_toggle").empty())
            {
                return false;
            }
            for (const auto& group : m_catalogue.groups)
            {
                if (is_selected(group.name) && group.restart_only)
                {
                    return false;
                }
            }
            return true;
        }

        void toggle_group(const launcher::s_patch_group& group)
        {
            if (!verified_selection())
            {
                m_saved_groups.clear();
            }
            if (is_selected(group.name))
            {
                std::erase(m_saved_groups, group.name);
            }
            else
            {
                for (const auto& other : group.incompatible)
                {
                    std::erase(m_saved_groups, other);
                }
                m_saved_groups.push_back(group.name);
            }
            m_saved_key = m_saved_groups.empty() ? std::string{} : m_catalogue.key;
            for (const auto& selected : m_catalogue.groups)
            {
                if (is_selected(selected.name) && !selected.aspect.empty())
                {
                    m_aspect = selected.aspect;
                }
            }
        }

        void draw_game(int width, bool idle)
        {
            draw_text("Game and runtime paths", 20, 125, 22, ink);
            const int input_width = width - 330;
            path_edit("Python (legacy)", m_python, 0, 163, input_width, idle, false);
            path_edit("Disc directory", m_disc, 1, 203, input_width, idle, true);
            path_edit("PNACH directory", m_patch, 2, 243, input_width, idle, true);
            path_edit("Native runner", m_runner, 3, 283, input_width, idle, false);
            path_edit("ORC bridge", m_bridge, 4, 323, input_width, idle, false);
            path_edit("Memory card", m_card, 5, 363, input_width, idle, false);
            draw_text("Presentation", 20, 416, 22, ink);
            const bool live_presentation = idle || (m_running && m_session_graphical);
            const char* aspects[] = {"4:3", "16:9", "21:9", "32:9", "native", "1:1"};
            for (int i = 0; i < 6; ++i)
            {
                if (button({20.0f + static_cast<float>(i * 93), 453, 85, 33},
                           aspects[i], live_presentation, m_aspect == aspects[i],
                           "Choose the display aspect ratio. This changes presentation, not the guest camera."))
                {
                    m_aspect = aspects[i];
                }
            }
            if (button({20, 496, 140, 34}, ("Scale " + std::to_string(m_scale) + "x").c_str(), idle, false,
                       "Cycle the internal rendering scale from 1x to 4x. Higher scales increase GPU work."))
            {
                m_scale = m_scale % 4 + 1;
            }
            if (button({168, 496, 170, 34}, m_upscale ? "Scale2x: On" : "Scale2x: Off", idle, false,
                       "Enable or disable Scale2x texture upscaling on the next launch."))
            {
                m_upscale = !m_upscale;
            }
            constexpr const char* modes[] = {"Auto", "Off", "Weave TFF", "Weave BFF", "Bob TFF",
                "Bob BFF", "Blend TFF", "Blend BFF", "Adaptive TFF", "Adaptive BFF"};
            if (button({346, 496, 230, 34}, (std::string("Deinterlace: ") + modes[m_deinterlace]).c_str(), live_presentation, false,
                       "Cycle the deinterlacing method. TFF and BFF select field order. Can change during graphical sessions."))
            {
                m_deinterlace = (m_deinterlace + 1) % 10;
            }
            if (button({20, 550, 220, 34}, "Import Python settings", idle, false, "Copy supported settings from the Python launcher. Its JSON is not modified."))
            {
                import_settings();
            }
            if (button({248, 550, 240, 34}, m_embed ? "Embedded game: On" : "Embedded game: Off", idle, false,
                       "Host the game in the Game view tab rather than in a separate window."))
            {
                m_embed = !m_embed;
            }
#ifdef MIPS_NATIVE_REPLAY_CLI
            if (button({496, 550, 220, 34}, m_native_replay ? "C++23 replay: On" : "C++23 replay: Off",
                       idle, m_native_replay, "Opt-in native replay, verified-IR recovery and Direct Boot/Game preparation."))
            {
                m_native_replay = !m_native_replay;
            }
            if (button({724, 550, 135, 34}, ("Profile " + std::to_string(m_native_profile)).c_str(),
                       idle && m_native_replay, false, "Native LLVM optimisation profile 0-5. Each profile has its own authenticated cache."))
            {
                m_native_profile = (m_native_profile + 1) % 6;
            }
#endif
            draw_text("Import copies supported settings only; the original JSON is not modified.", 20, 594, 16, muted);
            if (!m_migration_note.empty())
            {
                clipped_text(m_migration_note, 20, 620, width - 40, 25, 16, muted);
            }
        }

        void path_edit(const char* label, std::string& value, int id, int y, int width,
                       bool idle, bool directory)
        {
            constexpr const char* path_help[] = {
                "Python executable for the legacy backend only; not used by C++23 replay.",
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

        void draw_game_view(int width, int footer)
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

        void draw_patches(int width, int footer, bool idle)
        {
            if (button({20, 125, 155, 33}, "Refresh patches", idle, false, "Read and validate the patch catalogue for the selected disc and PNACH directory."))
            {
                refresh();
            }
            if (button({183, 125, 150, 33}, "Unpatched", idle, m_selected < 0 && m_saved_groups.empty(), "Clear the entire boot patch selection."))
            {
                m_selected = -1;
                m_saved_groups.clear();
                m_saved_key.clear();
            }
            constexpr const char* mode_help[] = {
                "Hybrid JIT: executable and mixed patches, with native ORC dispatch.",
                "Sparse AOT: executable-only patch overlay over original AOT.",
                "Authenticated: verified runtime pair or RAM-only selection.",
                "Optimized (retained): existing optimized executable and RAM selection; requires a memory card."};
            if (button({348, 125, 220, 33}, patch_mode_labels[m_patch_mode], idle, false, mode_help[m_patch_mode]))
            {
                m_patch_mode = (m_patch_mode + 1) % 4;
            }
            if (button({576, 125, 280, 33},
                       m_prepare_missing ? "Prepare missing pair: On" : "Prepare missing pair: Off",
                       idle && m_patch_mode == 2, false, "Allow Authenticated mode to prepare a missing executable runtime pair."))
            {
                m_prepare_missing = !m_prepare_missing;
            }
            const auto error = selection_error();
            const auto summary = m_running && m_session_direct ? std::string("Direct session; launcher patches not applied") :
                m_running && m_live.active() ? m_live.status() :
                m_saved_groups.empty() ? std::string(runtime_enabled("unpatched_orc") ?
                    "Unpatched ORC JIT launch" : "Unpatched launch") :
                std::to_string(m_saved_groups.size()) + " selected | " + patch_mode_labels[m_patch_mode] +
                " | " + (error.empty() ? (live_eligible() ? "Live capability verified at launch" :
                    "Authentication at launch; restart required") : error);
            clipped_text(summary, 20, 168, width - 40, 26, 16, muted);
            const int top = 202;
            const int count = static_cast<int>(m_catalogue.groups.size());
            const int table_height = std::min(std::max(84, 30 + count * 29),
                                              std::max(84, footer - top - 150));
            const int visible = std::max(1, (table_height - 30) / 29);
            if (accept_ui_input && CheckCollisionPointRec(ui_mouse(),
                {20, static_cast<float>(top), static_cast<float>(width - 40), static_cast<float>(table_height)}))
            {
                m_scroll -= static_cast<int>(GetMouseWheelMove());
            }
            m_scroll = std::clamp(m_scroll, 0, std::max(0, count - visible));
            const int kind_x = 390, aspect_x = 540, description_x = 620;
            ui_rectangle(20, top, width - 40, table_height, panel);
            draw_text("Group", 28, top + 6, 16, muted);
            draw_text("Kind / writes", kind_x, top + 6, 16, muted);
            draw_text("Aspect", aspect_x, top + 6, 16, muted);
            draw_text(m_running ? "Live status" : "Description", description_x, top + 6, 16, muted);
            for (int i = m_scroll; i < std::min(count, m_scroll + visible); ++i)
            {
                const auto& group = m_catalogue.groups[static_cast<std::size_t>(i)];
                const int row_y = top + 30 + (i - m_scroll) * 29;
                const Rectangle rect{20, static_cast<float>(row_y), static_cast<float>(width - 40), 29};
                const bool hover = CheckCollisionPointRec(ui_mouse(), rect);
                const bool available = idle ? supported(group) : m_running && m_live.can_toggle(group.name);
                const bool checked = m_running && m_session_direct ? false :
                    m_running && m_live.active() ? m_live.checked(group.name) :
                    m_saved_key == m_catalogue.key && is_selected(group.name);
                if (checked || (hover && available))
                {
                    ui_rectangle_rec(rect, accent);
                }
                else if (i % 2)
                {
                    ui_rectangle_rec(rect, background);
                }
                const Color color = available ? ink : muted;
                ui_rectangle_lines(29, row_y + 7, 15, 15, color);
                if (checked)
                {
                    ui_line(32, row_y + 14, 36, row_y + 18, color);
                    ui_line(36, row_y + 18, 42, row_y + 10, color);
                }
                clipped_text(group.name, 52, row_y + 5, kind_x - 60, 24, 16, color);
                clipped_text(group.kind + " / " + std::to_string(group.writes), kind_x,
                             row_y + 5, 145, 24, 16, color);
                clipped_text(group.aspect, aspect_x, row_y + 5, 75, 24, 16, color);
                const auto description = m_running ? (m_live.active() ? m_live.reason(group.name) :
                    std::string("Restart required")) : group.description;
                offer_tip(rect, group.name, group.name + (description.empty() ? "" : ": " + description));
                clipped_text(description, description_x, row_y + 5, width - description_x - 25,
                              24, 16, color);
                if (accept_ui_input && hover && available && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                {
                    m_selected = i;
                    if (idle)
                    {
                        toggle_group(group);
                    }
                    else
                    {
                        m_live_requested = group.name;
                    }
                }
            }
            const int details_y = top + table_height + 12;
            if (m_selected >= 0)
            {
                const auto& group = m_catalogue.groups[static_cast<std::size_t>(m_selected)];
                clipped_text(group.name, 20, details_y, width - 40, 28, 18, ink);
                // The row remains compact; show full text in the details area.
                std::string line;
                std::istringstream words(group.description);
                int y = details_y + 26;
                for (std::string word; words >> word;)
                {
                    const auto next = line.empty() ? word : line + " " + word;
                    if (!line.empty() && MeasureTextEx(ui_font, next.c_str(), 16.0f, 0.0f).x >
                        static_cast<float>(width - 40))
                    {
                        clipped_text(line, 20, y, width - 40, 20, 16, muted);
                        y += 20;
                        line = word;
                    }
                    else
                    {
                        line = next;
                    }
                    if (y > details_y + 66)
                    {
                        break;
                    }
                }
                clipped_text(line, 20, y, width - 40, 20, 16, muted);
            }
            else
            {
                draw_text("No patch selected.", 20, details_y, 16, muted);
            }
        }

        void draw_performance(bool idle)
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

        bool runtime_enabled(const char* key) const
        {
            return m_runtime_options.at(key) == "1";
        }

        template <std::size_t N>
        void cycle_option(std::string& value, const char* const (&choices)[N])
        {
            const auto found = std::find(std::begin(choices), std::end(choices), value);
            const auto index = found == std::end(choices) ? 0u :
                (static_cast<std::size_t>(found - std::begin(choices)) + 1u) % N;
            value = choices[index];
        }

        void set_session_limits(const std::string& mode)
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

        void draw_runtime_options(int width, int footer, bool idle, int page)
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

        bool native_direct_enabled() const
        {
#ifdef MIPS_NATIVE_REPLAY_CLI
            return m_native_replay && m_direct_tool != 2;
#else
            return false;
#endif
        }

        std::vector<std::string> direct_wrapper_options() const
        {
            std::vector<std::string> args;
            for (const auto& value : m_direct_args[static_cast<std::size_t>(m_direct_tool)])
            {
                if (!value.empty())
                {
                    args.push_back("--direct-arg=" + value);
                }
            }
            args.insert(args.end(), {"--aspect", m_aspect, "--deinterlace", std::to_string(m_deinterlace),
                "--scale", std::to_string(m_scale), "--texture-upscale", m_upscale ? "2" : "0"});
            if (!m_card.empty())
            {
                args.insert(args.end(), {"--memcard", m_card});
            }
            return args;
        }

#ifdef MIPS_NATIVE_REPLAY_CLI
        std::filesystem::path native_folder(bool reserve) const
        {
            const auto parent = std::filesystem::canonical(m_session_dir);
            for (unsigned i = 1; i <= 4096u; ++i)
            {
                const auto candidate = parent / ("native-" + std::to_string(i));
                if (reserve ? std::filesystem::create_directory(candidate) :
                    (!std::filesystem::exists(candidate) &&
                     !std::filesystem::is_symlink(std::filesystem::symlink_status(candidate))))
                {
                    return candidate;
                }
            }
            throw std::runtime_error("Native session directory limit reached.");
        }

        std::vector<std::string> native_direct_preview_args() const
        {
            auto options = direct_wrapper_options();
            const bool graphical = launcher::contains_name(
                m_direct_args[static_cast<std::size_t>(m_direct_tool)], "--gs-webgpu-window");
            if (graphical)
            {
                options.insert(options.end(), {"--aspect-file", path_utf8(m_aspect_path),
                    "--deinterlace-file", path_utf8(m_deinterlace_path)});
                if (m_embed && m_viewport.ready())
                {
                    options.insert(options.end(), {"--parent-hwnd", m_viewport.handle_string()});
                }
            }
            std::vector<std::string> args{MIPS_NATIVE_CATALOGUE_CLI, "direct-preparation-preview",
                ".", direct_tools[m_direct_tool], MIPS_NATIVE_REPLAY_CLI, MIPS_NATIVE_REPLAY_COMPILER,
                path_utf8(native_folder(false) / "replay")};
            args.insert(args.end(), options.begin(), options.end());
            return args;
        }
#endif

        std::string direct_key() const
        {
            return m_python + "\n" + m_runner + "\n" + std::to_string(m_direct_tool) + "\n" +
                std::to_string(native_direct_enabled()) + "\n" + std::to_string(m_embed) + "\n" +
                launcher::pack_names(direct_wrapper_options());
        }

        std::vector<std::string> direct_command_args(const char* action, bool help = false) const
        {
            std::vector<std::string> args;
#ifdef MIPS_NATIVE_CATALOGUE_CLI
            if (m_direct_tool == 2)
            {
                const bool launch = std::string_view(action) == "direct-launch";
                args = {MIPS_NATIVE_CATALOGUE_CLI,
                    launch ? "direct-runner-launch" : "direct-runner-preview", ".", m_runner};
                if (launch)
                {
                    args.push_back(path_utf8(m_session_dir));
                }
            }
            else
#endif
            {
                args = command(action);
                args.insert(args.end(), {"--direct-tool", direct_tools[m_direct_tool], "--runner", m_runner});
            }
            if (help)
            {
                args.push_back("--direct-help");
            }
            else
            {
                for (const auto& value : m_direct_args[static_cast<std::size_t>(m_direct_tool)])
                {
                    if (!value.empty())
                    {
                        args.push_back("--direct-arg=" + value);
                    }
                }
            }
            return args;
        }

        void request_direct(int action)
        {
#ifdef MIPS_NATIVE_REPLAY_CLI
            if (action == 2 && native_direct_enabled())
            {
                try
                {
                    if (m_process.start(native_direct_preview_args(), m_direct_path, m_status))
                    {
                        m_direct_pending = action;
                        m_status = "Building native Direct invocation...";
                    }
                }
                catch (const std::exception& error)
                {
                    m_status = error.what();
                }
                return;
            }
#endif
#ifdef MIPS_NATIVE_CATALOGUE_CLI
            const auto args = action == 3 ? std::vector<std::string>{
                MIPS_NATIVE_CATALOGUE_CLI, "direct-options", direct_tools[m_direct_tool]} :
                action == 1 ? std::vector<std::string>{MIPS_NATIVE_CATALOGUE_CLI,
                    "direct-defaults", ".", m_disc, direct_tools[m_direct_tool]} :
                direct_command_args("direct-preview");
#else
            const auto args = action == 3 ? std::vector<std::string>{
                m_python, "-u", "tools_r5900/native_launcher_backend.py", "direct-options",
                "--direct-tool", direct_tools[m_direct_tool]} :
                direct_command_args(action == 1 ? "direct-defaults" : "direct-preview");
#endif
            if (m_process.start(args, m_direct_path, m_status))
            {
                m_direct_pending = action;
                m_status = action == 1 ? "Resolving Direct defaults..." :
                    action == 3 ? "Loading Direct options..." : "Building Direct invocation...";
            }
        }

        void draw_direct_form(int width, int footer, bool idle)
        {
            const auto tool = static_cast<std::size_t>(m_direct_tool);
            const auto& options = m_direct_options[tool];
            auto& args = m_direct_args[tool];
            if (options.empty())
            {
                draw_text("Load the option metadata to edit this tool.", 20, 215, 16, muted);
                if (button({20, 246, 190, 32}, "Load options", idle))
                {
                    request_direct(3);
                }
                return;
            }
            const auto projection = launcher::project_direct(options, args);
            if (!projection)
            {
                draw_text("This argv cannot be edited safely as a form. Switch to Literal argv.", 20, 215, 16, ink);
                return;
            }
            std::vector<std::string> groups;
            for (const auto& option : options)
            {
                if (!launcher::contains_name(groups, option.group))
                {
                    groups.push_back(option.group);
                }
            }
            m_direct_group = std::clamp(m_direct_group, 0, static_cast<int>(groups.size()) - 1);
            if (button({190, 168, 32, 30}, "<", true, false, "Previous option group."))
            {
                m_direct_group = (m_direct_group + static_cast<int>(groups.size()) - 1) % static_cast<int>(groups.size());
                m_direct_scroll = 0;
                m_focus = -1;
            }
            if (button({228, 168, 174, 30}, groups[static_cast<std::size_t>(m_direct_group)].c_str(),
                       true, false, "Next option group."))
            {
                m_direct_group = (m_direct_group + 1) % static_cast<int>(groups.size());
                m_direct_scroll = 0;
                m_focus = -1;
            }
            const auto error = launcher::direct_form_error(options, args);
            clipped_text(error.empty() ? "Blank options are omitted." : error,
                         412, 175, width - 605, 24, 16, muted);
            struct s_row { std::size_t option, occurrence; };
            std::vector<s_row> rows;
            for (std::size_t i = 0; i < options.size(); ++i)
            {
                if (options[i].group == groups[static_cast<std::size_t>(m_direct_group)])
                {
                    const auto count = projection->rows[i].size();
                    for (std::size_t j = 0; j < (options[i].kind == "repeat" ? count + 1 : 1); ++j)
                    {
                        rows.push_back({i, j});
                    }
                }
            }
            constexpr int top = 210;
            const int visible = std::max(1, (footer - 88 - top - 10) / 36);
            const int maximum = std::max(0, static_cast<int>(rows.size()) - visible);
            if (accept_ui_input && CheckCollisionPointRec(ui_mouse(),
                {20, static_cast<float>(top), static_cast<float>(width - 40), static_cast<float>(footer - 88 - top)}))
            {
                const int wheel = static_cast<int>(GetMouseWheelMove());
                if (wheel)
                {
                    m_direct_scroll -= wheel;
                    m_focus = -1;
                }
            }
            if (button({static_cast<float>(width - 92), 168, 32, 30}, "-",
                       m_direct_scroll > 0, false, "Scroll up through the current group."))
            {
                --m_direct_scroll;
                m_focus = -1;
            }
            if (button({static_cast<float>(width - 54), 168, 32, 30}, "+",
                       m_direct_scroll < maximum, false, "Scroll down through the current group."))
            {
                ++m_direct_scroll;
                m_focus = -1;
            }
            m_direct_scroll = std::clamp(m_direct_scroll, 0, maximum);
            const auto row_count = std::to_string(m_direct_scroll + 1) + "-" +
                std::to_string(std::min(static_cast<int>(rows.size()), m_direct_scroll + visible)) +
                "/" + std::to_string(rows.size());
            clipped_text(row_count, width - 185, 175, 86, 24, 16, muted);
            for (int row = m_direct_scroll; row < std::min(static_cast<int>(rows.size()), m_direct_scroll + visible); ++row)
            {
                const auto entry = rows[static_cast<std::size_t>(row)];
                const auto& option = options[entry.option];
                const auto& positions = projection->rows[entry.option];
                const bool present = entry.occurrence < positions.size();
                const int y = top + (row - m_direct_scroll) * 36;
                const int id = 1000 + static_cast<int>(entry.option * 257 + entry.occurrence);
                const std::string label = option.name + (option.required() ? " *" :
                    option.kind == "repeat" ? " [" + std::to_string(entry.occurrence + 1) + "]" : "");
                std::string help = option.help;
                if (!option.initial.empty())
                {
                    help += " | Default: " + option.initial;
                }
                offer_tip({20, static_cast<float>(y), static_cast<float>(width - 40), 29}, label, help);
                bool changed = false;
                const auto apply = [&](std::string_view value, bool remove = false)
                {
                    if (launcher::change_direct_value(args, options, entry.option, entry.occurrence, value, remove))
                    {
                        changed = true;
                    }
                    else
                    {
                        m_status = "Direct edit refused: check argument order or size.";
                        m_focus = -1;
                    }
                };
                if (option.kind == "flag")
                {
                    clipped_text(label, 20, y + 7, 274, 24, 16, muted);
                    if (button({300, static_cast<float>(y), 130, 29}, present ? "On" : "Off", idle, present))
                    {
                        apply({}, present);
                    }
                }
                else if (!option.choices.empty())
                {
                    clipped_text(label, 20, y + 7, 274, 24, 16, muted);
                    const auto value = present ? launcher::direct_value(option, args[positions[entry.occurrence]]) : "";
                    if (button({300, static_cast<float>(y), 230, 29}, value.empty() ? "(omitted)" : value.c_str(), idle))
                    {
                        const auto it = std::find(option.choices.begin(), option.choices.end(), value);
                        if (it == option.choices.end())
                        {
                            apply(option.choices.front());
                        }
                        else if (std::next(it) == option.choices.end())
                        {
                            apply({}, present);
                        }
                        else
                        {
                            apply(*std::next(it));
                        }
                    }
                }
                else
                {
                    std::string value = present ? launcher::direct_value(option, args[positions[entry.occurrence]]) : "";
                    const auto before = value;
                    const bool directory = option.kind == "directory" || option.kind == "required-directory";
                    const bool file = option.kind == "file" || option.kind == "positional" ||
                        option.name == "--iop-irx";
                    const bool output = option.kind == "output" || option.kind == "required-output";
                    const bool picker = directory || file || output;
                    const int input_width = width - 410 - (picker ? 100 : 0);
                    edit(label.c_str(), value, id, y, input_width, idle, 280);
                    if (value != before)
                    {
                        apply(value);
                    }
                    if (!changed && picker && button({static_cast<float>(304 + input_width), static_cast<float>(y), 94, 29},
                            "Browse", idle))
                    {
                        if (const auto selected = launcher::browse_path(GetWindowHandle(), directory, value, output))
                        {
                            apply(*selected);
                            m_focus = -1;
                        }
                    }
                    if (!changed && present && button({static_cast<float>(width - 102), static_cast<float>(y), 82, 29},
                            "Remove", idle))
                    {
                        apply({}, true);
                        m_focus = -1;
                    }
                }
                if (changed)
                {
                    m_direct_preview.clear();
                    break; // Reproject the modified argv next frame.
                }
            }
        }

        void draw_direct(int width, int footer, bool idle)
        {
            draw_text("Direct command", 20, 125, 22, ink);
            const char* tool_label = native_direct_enabled() ?
                (m_direct_tool == 0 ? "Boot session (C++23)" : "Game runner (C++23)") : direct_tools[m_direct_tool];
            if (button({240, 125, 220, 32}, tool_label, idle, false, "Cycle Direct tools. The C++23 replay setting selects the preparation backend."))
            {
                m_direct_tool = (m_direct_tool + 1) % 3;
                m_direct_group = 0;
                m_direct_scroll = 0;
                if (m_direct_structured && m_direct_options[static_cast<std::size_t>(m_direct_tool)].empty())
                {
                    request_direct(3);
                }
                m_focus = -1;
                m_direct_preview.clear();
            }
            if (button({468, 125, 135, 32}, "Load defaults", idle, false, "Replace the current tool arguments with resolved launch defaults."))
            {
                request_direct(1);
            }
            if (button({611, 125, 115, 32}, "Tool help", idle, false, "Run the selected tool with --help; view its output in Output."))
            {
                m_direct_help_requested = true;
            }
            if (button({734, 125, 110, 32}, "Preview", idle, false, "Resolve the exact command without launching the game."))
            {
                request_direct(2);
            }
            const bool preview = !m_direct_preview.empty() && m_direct_preview_key == direct_key();
            if (button({852, 125, 108, 32}, "Copy", idle && preview, false, "Copy the current resolved command to the clipboard."))
            {
                SetClipboardText(m_direct_preview.c_str());
                m_status = "Direct invocation copied.";
            }
            auto& args = m_direct_args[static_cast<std::size_t>(m_direct_tool)];
            if (button({20, 168, 160, 30}, m_direct_structured ? "View: Form" : "View: Literal argv",
                       idle, m_direct_structured, "Switch between structured options and exact argv."))
            {
                m_direct_structured = !m_direct_structured;
                m_direct_scroll = 0;
                m_focus = -1;
                if (m_direct_structured && m_direct_options[static_cast<std::size_t>(m_direct_tool)].empty())
                {
                    request_direct(3);
                }
            }
            if (m_direct_structured)
            {
                draw_direct_form(width, footer, idle && !m_process.active());
            }
            else
            {
                if (button({190, 168, 125, 30}, "Add argument", idle && args.size() < 256, false, "Append one literal argv element."))
                {
                    args.emplace_back();
                    m_direct_scroll = static_cast<int>(args.size());
                    m_focus = -1;
                }
                if (button({323, 168, 125, 30}, "Paste lines", idle && args.size() < 256, false, "Append each nonempty clipboard line as one literal argument."))
                {
                    if (const char* clipboard = GetClipboardText())
                    {
                        std::istringstream input(clipboard);
                        for (std::string line; std::getline(input, line) && args.size() < 256;)
                        {
                            if (!line.empty() && line.back() == '\r')
                            {
                                line.pop_back();
                            }
                            if (!line.empty() && line.size() <= 8192 &&
                                line.find_first_of("\r\n\t") == std::string::npos)
                            {
                                args.push_back(line);
                                if (launcher::pack_names(args).size() > 8192)
                                {
                                    args.pop_back();
                                    break;
                                }
                            }
                        }
                    }
                }
                clipped_text("One literal argument per row. No shell.", 460, 176, width - 480, 22, 16, muted);
                const int top = 210;
                const int preview_y = footer - 88;
                const int visible = std::max(1, (preview_y - top - 10) / 36);
                const int count = static_cast<int>(args.size());
                const int maximum = std::max(0, count - visible);
                if (accept_ui_input && CheckCollisionPointRec(ui_mouse(),
                    {20, static_cast<float>(top), static_cast<float>(width - 40), static_cast<float>(preview_y - top)}))
                {
                    const int wheel = static_cast<int>(GetMouseWheelMove());
                    if (wheel)
                    {
                        m_direct_scroll -= wheel;
                        m_focus = -1;
                    }
                }
                m_direct_scroll = std::clamp(m_direct_scroll, 0, maximum);
                for (int i = m_direct_scroll; i < std::min(count, m_direct_scroll + visible); ++i)
                {
                    const int y = top + (i - m_direct_scroll) * 36;
                    const auto label = "Argument " + std::to_string(i + 1);
                    edit(label.c_str(), args[static_cast<std::size_t>(i)], 500 + i, y, width - 280, idle, 170, "One literal argument, including spaces; no shell expansion.");
                    if (button({static_cast<float>(width - 82), static_cast<float>(y), 62, 29}, "Remove", idle, false, "Remove this argument from the invocation."))
                    {
                        args.erase(args.begin() + i);
                        m_focus = -1;
                        break;
                    }
                }
            }
            const int preview_y = footer - 88;
            const auto caption = std::to_string(args.size()) + " arguments | " +
                (preview ? "Invocation preview (use arrows or Copy for the full command)" :
                           "Preview is not current");
            draw_text(caption.c_str(), 20, preview_y, 16, muted);
            ui_rectangle(20, preview_y + 26, width - 40, 36, panel);
            if (preview)
            {
                const auto end = m_direct_preview.size();
                m_direct_preview_offset = std::min(m_direct_preview_offset, end);
                if (button({static_cast<float>(width - 118), static_cast<float>(preview_y + 28), 42, 30},
                           "<", m_direct_preview_offset > 0))
                {
                    auto offset = m_direct_preview_offset > 48 ? m_direct_preview_offset - 48 : 0;
                    while (offset > 0 && offset < end &&
                           (static_cast<unsigned char>(m_direct_preview[offset]) & 0xc0u) == 0x80u)
                    {
                        --offset;
                    }
                    m_direct_preview_offset = offset;
                }
                if (button({static_cast<float>(width - 70), static_cast<float>(preview_y + 28), 42, 30},
                           ">", m_direct_preview_offset < end))
                {
                    auto offset = std::min(end, m_direct_preview_offset + 48);
                    while (offset < end &&
                           (static_cast<unsigned char>(m_direct_preview[offset]) & 0xc0u) == 0x80u)
                    {
                        ++offset;
                    }
                    m_direct_preview_offset = offset;
                }
                clipped_text(m_direct_preview.substr(m_direct_preview_offset), 28, preview_y + 33,
                             width - 158, 25, 16, ink);
            }
        }

        static std::string path_utf8(const std::filesystem::path& path)
        {
            const auto value = path.u8string();
            return std::string(value.begin(), value.end());
        }

        bool publish_presentation(const std::filesystem::path& destination, const std::string& value)
        {
            auto temporary = destination;
            temporary += ".tmp";
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output << value;
            output.close();
            return output && launcher::replace_file(temporary, destination);
        }

        void update_presentation()
        {
            if (m_aspect != m_published_aspect)
            {
                if (publish_presentation(m_aspect_path, m_aspect))
                {
                    m_published_aspect = m_aspect;
                }
                else
                {
                    m_aspect = m_published_aspect;
                    m_status = "Could not publish aspect change.";
                }
            }
            if (m_deinterlace != m_published_deinterlace)
            {
                if (publish_presentation(m_deinterlace_path, std::to_string(m_deinterlace)))
                {
                    m_published_deinterlace = m_deinterlace;
                }
                else
                {
                    m_deinterlace = m_published_deinterlace;
                    m_status = "Could not publish deinterlace change.";
                }
            }
        }

        void apply_settings(const launcher::t_settings& settings)
        {
            const auto read = [&](const char* key, std::string& value)
            {
                if (const auto found = settings.find(key); found != settings.end())
                {
                    value = found->second;
                }
            };
            m_runtime_options = launcher::restore_runtime_settings(settings);
            m_direct_tool = launcher::bounded_setting(settings, "direct_tool", 0, 0, 2);
            m_direct_structured = launcher::bounded_setting(settings, "direct_structured", 1, 0, 1) != 0;
            m_direct_group = 0;
            for (std::size_t i = 0; i < m_direct_args.size(); ++i)
            {
                m_direct_args[i].clear();
                if (const auto found = settings.find("direct_argv_" + std::to_string(i)); found != settings.end())
                {
                    if (const auto values = launcher::unpack_names(found->second, false, false);
                        values && values->size() <= 256)
                    {
                        m_direct_args[i] = *values;
                    }
                }
            }
            m_direct_preview.clear();
            m_direct_scroll = 0;
            read("python", m_python);
            read("disc", m_disc);
            read("patch", m_patch);
            read("runner", m_runner);
            read("bridge", m_bridge);
            read("card", m_card);
            read("aspect", m_aspect);
            if (m_aspect != "4:3" && m_aspect != "16:9" && m_aspect != "21:9" &&
                m_aspect != "32:9" && m_aspect != "native" && m_aspect != "1:1")
            {
                m_aspect = "4:3";
            }
            m_scale = launcher::bounded_setting(settings, "scale", m_scale, 1, 4);
            m_upscale = launcher::bounded_setting(settings, "upscale", 0, 0, 1) != 0;
            m_deinterlace = launcher::bounded_setting(settings, "deinterlace", 0, 0, 9);
            m_discovery = launcher::bounded_setting(settings, "discovery", 128, 0, 128);
            m_idle_skip = launcher::bounded_setting(settings, "idle_skip", 1, 0, 1) != 0;
            m_embed = launcher::bounded_setting(settings, "embed", 1, 0, 1) != 0;
#ifdef MIPS_NATIVE_REPLAY_CLI
            m_native_replay = launcher::bounded_setting(settings, "native_replay", 0, 0, 1) != 0;
            m_native_profile = launcher::bounded_setting(settings, "native_profile", 0, 0, 5);
#endif
            m_speed = launcher::bounded_setting(settings, "speed", 100, 0, 200);
            if (m_speed != 0 && m_speed != 50 && m_speed != 100 && m_speed != 150 && m_speed != 200)
            {
                m_speed = 100;
            }
            m_saved_groups.clear();
            m_saved_key.clear();
            m_migration_note.clear();
            read("patch_key", m_saved_key);
            if (const auto groups = settings.find("patch_groups"); groups != settings.end())
            {
                if (const auto names = launcher::unpack_names(groups->second))
                {
                    m_saved_groups = *names;
                }
                else
                {
                    m_migration_note = "Invalid saved patch selection; reselect patches.";
                }
            }
            else if (const auto old = settings.find("patch_group");
                     old != settings.end() && !old->second.empty())
            {
                m_saved_groups.push_back(old->second);
            }
            std::string mode;
            read("patch_mode", mode);
            m_patch_mode = 0;
            for (int i = 0; i < 4; ++i)
            {
                if (mode == patch_modes[i])
                {
                    m_patch_mode = i;
                }
            }
            m_prepare_missing = launcher::bounded_setting(settings, "prepare_missing", 0, 0, 1) != 0;
            read("migration_note", m_migration_note);
            m_catalogue = {};
            m_selected = -1;
        }

        bool save_settings() const
        {
            const auto packed = launcher::pack_names(m_saved_groups);
            if (packed.size() > 8192)
            {
                return false;
            }
            launcher::t_settings settings{
                {"python", m_python}, {"disc", m_disc}, {"patch", m_patch}, {"runner", m_runner},
                {"bridge", m_bridge}, {"card", m_card}, {"aspect", m_aspect},
                {"scale", std::to_string(m_scale)}, {"upscale", std::to_string(m_upscale)},
                {"deinterlace", std::to_string(m_deinterlace)}, {"speed", std::to_string(m_speed)},
                {"discovery", std::to_string(m_discovery)}, {"idle_skip", std::to_string(m_idle_skip)},
                {"patch_key", m_saved_key}, {"patch_groups", packed},
                {"patch_mode", patch_modes[m_patch_mode]}, {"prepare_missing", std::to_string(m_prepare_missing)},
                {"embed", std::to_string(m_embed)}};
#ifdef MIPS_NATIVE_REPLAY_CLI
            settings.emplace("native_replay", std::to_string(m_native_replay));
            settings.emplace("native_profile", std::to_string(m_native_profile));
#endif
            settings.insert(m_runtime_options.begin(), m_runtime_options.end());
            if (const auto placement = launcher::get_window_placement(GetWindowHandle()))
            {
                launcher::save_window_settings(settings, *placement);
            }
            settings.emplace("direct_tool", std::to_string(m_direct_tool));
            settings.emplace("direct_structured", std::to_string(m_direct_structured));
            for (std::size_t i = 0; i < m_direct_args.size(); ++i)
            {
                const auto argv = launcher::pack_names(m_direct_args[i]);
                if (argv.size() > 8192)
                {
                    return false;
                }
                settings.emplace("direct_argv_" + std::to_string(i), argv);
            }
            const auto temporary = m_session_dir / "settings.tmp";
            {
                std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
                launcher::write_settings(stream, settings);
                stream.close();
                if (!stream)
                {
                    return false;
                }
            }
            return launcher::replace_file(temporary, m_settings_path);
        }

        void import_settings()
        {
#ifdef MIPS_NATIVE_CATALOGUE_CLI
            m_importing = m_process.start({MIPS_NATIVE_CATALOGUE_CLI, "launcher-import-settings",
                                          ".", "runtime/ps2-launcher-settings.json"}, m_import_path, m_status);
#else
            m_importing = m_process.start({m_python, "-u", "tools_r5900/native_launcher_backend.py",
                                          "import-settings"}, m_import_path, m_status);
#endif
            if (m_importing)
            {
                m_status = "Importing existing Python settings...";
            }
        }

        void edit(const char* label, std::string& value, int id, int y, int width, bool enabled,
                  int label_width = 170, std::string_view help = {})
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
#ifdef MIPS_NATIVE_CATALOGUE_CLI
            // Reuse the existing asynchronous process, log and strict
            // catalogue parser. A native refusal never falls back to Python.
            const std::vector<std::string> args{MIPS_NATIVE_CATALOGUE_CLI,
                "launcher-catalogue", m_disc, m_patch};
#else
            const auto args = command("catalogue");
#endif
            m_refreshing = m_process.start(args, m_catalogue_path, m_status);
            if (m_refreshing)
            {
                m_status = "Inspecting PNACH...";
            }
        }

        void launch()
        {
            if (const auto error = selection_error(); !error.empty())
            {
                m_status = error;
                return;
            }
            for (const auto& group : m_catalogue.groups)
            {
                if (is_selected(group.name) && !group.aspect.empty())
                {
                    m_aspect = group.aspect;
                }
            }
#ifdef MIPS_NATIVE_REPLAY_CLI
            if (m_native_replay)
            {
                const auto& mode = m_runtime_options.at("session_mode");
                const bool automatic = mode == "Automatic" && m_saved_groups.empty() &&
                    !runtime_enabled("unpatched_orc");
                const bool quick_probe = mode == "Quick probe" && m_saved_groups.empty() &&
                    !runtime_enabled("unpatched_orc");
                const bool matched = mode == "Matched neutral/Cross" && m_saved_groups.empty() &&
                    !runtime_enabled("unpatched_orc");
                const bool recover = mode == "Recover translation cache" && m_saved_groups.empty() &&
                    !runtime_enabled("unpatched_orc") && !runtime_enabled("accept_ir");
                if ((mode != "Full replay" && !automatic && !quick_probe && !matched && !recover) ||
                    (!matched && !recover && (!runtime_enabled("precompile_all") ||
                    !runtime_enabled("cache_miss_resume") || !runtime_enabled("fast_overlays"))))
                {
                    m_status = "C++23 requires Full replay, unpatched Automatic, Quick probe, matched replay or verified-IR recovery.";
                    return;
                }
                if (runtime_enabled("unpatched_orc") && (!m_saved_groups.empty() || m_discovery == 0))
                {
                    m_status = "Unpatched ORC requires no selected patches and a positive discovery budget.";
                    return;
                }
                if (!m_saved_groups.empty() && (m_disc != m_catalogue_disc || m_patch != m_catalogue_patch))
                {
                    m_status = "Disc or PNACH directory changed; refresh patches.";
                    return;
                }
                if (!m_saved_groups.empty() && (m_patch_mode == 3 || (m_patch_mode != 0 && m_discovery != 0)))
                {
                    m_status = "Native patches require Hybrid JIT or Sparse AOT/Authenticated with zero discovery; retained optimized pairs require legacy.";
                    return;
                }
                start_session({}, !quick_probe && !matched && !recover && runtime_enabled("window"), false, true);
                return;
            }
#endif
            auto args = command("launch");
            args.insert(args.end(), {"--aspect", m_aspect, "--scale", std::to_string(m_scale),
                                     "--texture-upscale", m_upscale ? "2" : "0",
                                     "--deinterlace", std::to_string(m_deinterlace),
                                     "--speed", std::to_string(m_speed),
                                     "--discover-misses", std::to_string(m_discovery),
                                     "--idle-skip", m_idle_skip ? "1" : "0"});
            if (!m_card.empty())
            {
                args.insert(args.end(), {"--memcard", m_card});
            }
            if (!m_saved_groups.empty())
            {
                if (m_disc != m_catalogue_disc || m_patch != m_catalogue_patch)
                {
                    m_status = "Disc or PNACH directory changed; refresh patches.";
                    return;
                }
                args.insert(args.end(), {"--catalogue-key", m_catalogue.key,
                    "--patch-mode", patch_modes[m_patch_mode], "--runner", m_runner});
                if (m_patch_mode == 0)
                {
                    args.insert(args.end(), {"--bridge", m_bridge});
                }
                if (m_patch_mode == 2 && m_prepare_missing)
                {
                    args.push_back("--prepare-missing");
                }
                for (const auto& group : m_catalogue.groups)
                {
                    if (is_selected(group.name))
                    {
                        args.push_back("--group=" + group.name);
                    }
                }
                if (m_patch_mode <= 1)
                {
                    args.insert(args.end(), {"--toggle-fields", m_runtime_options.at("hybrid_toggle"),
                        "--data-toggle-fields", m_runtime_options.at("hybrid_data_toggle")});
                }
            }
            else
            {
                for (const auto& [key, value] : m_runtime_options)
                {
                    args.push_back("--runtime-option=" + key + "=" + value);
                }
                if (runtime_enabled("unpatched_orc"))
                {
                    args.insert(args.end(), {"--bridge", m_bridge});
                }
            }
            const auto& mode = m_runtime_options.at("session_mode");
            const bool graphical = !m_saved_groups.empty() ||
                (runtime_enabled("window") && (mode == "Full replay" || mode == "Automatic"));
            start_session(std::move(args), graphical, false);
        }

        void launch_direct(bool help)
        {
            if (!help && m_direct_structured)
            {
                const auto tool = static_cast<std::size_t>(m_direct_tool);
                if (m_direct_options[tool].empty())
                {
                    m_status = "Load Direct options before launching the structured form.";
                    return;
                }
                if (const auto error = launcher::direct_form_error(m_direct_options[tool], m_direct_args[tool]);
                    !error.empty())
                {
                    m_status = error;
                    return;
                }
            }
            const auto& values = m_direct_args[static_cast<std::size_t>(m_direct_tool)];
            const bool graphical = !help && launcher::contains_name(values, "--gs-webgpu-window");
#ifdef MIPS_NATIVE_REPLAY_CLI
            if (native_direct_enabled())
            {
                if (help)
                {
                    start_session({MIPS_NATIVE_CATALOGUE_CLI, "direct-preparation-help",
                        direct_tools[m_direct_tool]}, false, true);
                }
                else
                {
                    start_session(direct_wrapper_options(), graphical, true, true);
                }
                return;
            }
#endif
            auto args = direct_command_args("direct-launch", help);
            args.insert(args.end(), {"--aspect", m_aspect, "--deinterlace", std::to_string(m_deinterlace),
                "--scale", std::to_string(m_scale), "--texture-upscale", m_upscale ? "2" : "0"});
            if (!help && !m_card.empty())
            {
                args.insert(args.end(), {"--memcard", m_card});
            }
            start_session(std::move(args), graphical, true);
        }

#ifdef MIPS_NATIVE_REPLAY_CLI
        std::vector<std::string> native_launch(bool graphical)
        {
            const auto absolute = [](std::string_view raw)
            {
                if (raw.empty() || raw.find('\0') != raw.npos)
                {
                    throw std::runtime_error("Native tool path missing; configure MIPS_NATIVE_REPLAY_CLI and MIPS_NATIVE_REPLAY_COMPILER.");
                }
                return std::filesystem::absolute(std::filesystem::path(std::u8string(
                    reinterpret_cast<const char8_t*>(raw.data()), raw.size()))).lexically_normal();
            };
            launcher::s_native_launch launch;
            launch.cli = absolute(MIPS_NATIVE_REPLAY_CLI);
            launch.workspace = std::filesystem::canonical(std::filesystem::current_path());
            launch.disc = absolute(m_disc);
            launch.runner = absolute(m_runner);
            launch.recompiler = launch.runner.parent_path() / "ee_recomp.exe";
            launch.compiler = absolute(MIPS_NATIVE_REPLAY_COMPILER);
            for (const auto* path : {&launch.cli, &launch.recompiler, &launch.compiler})
            {
                if (!std::filesystem::is_regular_file(*path))
                {
                    throw std::runtime_error("Missing native replay tool: " + path_utf8(*path));
                }
            }
            launch.runner_hash = ps2_backend::digest_regular_file(launch.runner).sha256;
            launch.profile = static_cast<unsigned>(m_native_profile);
            launch.workers = std::clamp(std::thread::hardware_concurrency(), 1u, 64u);
            const auto& jobs = m_runtime_options.at("numeric_emit_jobs");
            if (!jobs.empty())
            {
                unsigned value{};
                const auto parsed = std::from_chars(jobs.data(), jobs.data() + jobs.size(), value);
                if (parsed.ec != std::errc{} || parsed.ptr != jobs.data() + jobs.size() || value == 0 || value > 64u)
                {
                    throw std::runtime_error("Native compile jobs must be 1-64 or blank.");
                }
                launch.workers = value;
            }
            launch.miss_budget = static_cast<unsigned>(m_discovery);
            const auto folder = native_folder(true);
            launch.session = folder / "replay";
            launch.settings = folder / "settings.json";
            ps2_backend::t_json settings{{"runtime", m_runtime_options}, {"aspect", m_aspect},
                {"scale", std::to_string(m_scale)}, {"texture_upscale", m_upscale ? "2" : "0"},
                {"deinterlace", std::to_string(m_deinterlace)}, {"speed", std::to_string(m_speed)},
                {"memcard", m_card}, {"discard_card_writes", false}};
            if (graphical)
            {
                settings["aspect_file"] = path_utf8(std::filesystem::absolute(m_aspect_path));
                settings["deinterlace_file"] = path_utf8(std::filesystem::absolute(m_deinterlace_path));
            }
            if (m_session_embedded)
            {
                const auto text = m_viewport.handle_string();
                std::uint64_t value{};
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
                if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value == 0)
                {
                    throw std::runtime_error("Invalid embedded viewport HWND.");
                }
                settings["parent_hwnd"] = value;
            }
            if (runtime_enabled("unpatched_orc"))
            {
                const auto bridge = absolute(m_bridge);
                settings["orc_bridge"] = path_utf8(bridge);
                settings["orc_bridge_sha256"] = ps2_backend::digest_regular_file(bridge).sha256;
            }
            if (!m_saved_groups.empty())
            {
                ps2_backend::t_json patch{{"directory", path_utf8(absolute(m_patch))},
                    {"catalogue_key", m_catalogue.key}, {"mode", patch_modes[m_patch_mode]},
                    {"groups", m_saved_groups}, {"live", live_eligible()}};
                if (m_patch_mode == 2 && m_prepare_missing)
                {
                    patch["prepare_missing"] = true;
                }
                if (m_patch_mode == 2)
                {
                    settings["discard_card_writes"] = true;
                }
                if (m_patch_mode == 0)
                {
                    const auto bridge = absolute(m_bridge);
                    patch["bridge"] = path_utf8(bridge);
                    patch["bridge_sha256"] = ps2_backend::digest_regular_file(bridge).sha256;
                }
                settings["patch"] = std::move(patch);
                settings["runtime"]["runtime_idle_skip"] = m_idle_skip ? "1" : "0";
            }
            // The child repeats all validation under its own generation locks.
            const auto typed = ps2_backend::read_native_replay_request(launch.workspace, launch.disc, settings);
            const auto plan = ps2_backend::plan_native_replay(typed, launch.session);
            std::ofstream output(launch.settings, std::ios::binary);
            output << settings.dump(2) << '\n';
            output.close();
            if (!output)
            {
                throw std::runtime_error("Cannot publish native replay settings.");
            }
            if (plan.patch && plan.patch->live &&
                !m_live.await_native(launch.session / "live", m_saved_groups))
            {
                throw std::runtime_error("Cannot attach native live group controller.");
            }
            trace("Native replay evidence: " + path_utf8(launch.session));
            return launcher::native_replay_arguments(launch);
        }
#endif

        void start_session(std::vector<std::string> args, bool graphical, bool direct, bool native = false)
        {
            if (!save_settings())
            {
                m_status = "Could not save settings; launch refused.";
                return;
            }
            m_session_embedded = m_embed && graphical;
            m_session_graphical = graphical;
            m_session_direct = direct;
            if (graphical)
            {
                if (!publish_presentation(m_aspect_path, m_aspect) ||
                    !publish_presentation(m_deinterlace_path, std::to_string(m_deinterlace)))
                {
                    m_status = "Cannot prepare presentation settings.";
                    return;
                }
                m_published_aspect = m_aspect;
                m_published_deinterlace = m_deinterlace;
                if (!native || direct)
                {
                    args.insert(args.end(), {"--aspect-file", path_utf8(m_aspect_path),
                        "--deinterlace-file", path_utf8(m_deinterlace_path)});
                }
            }
            if (m_session_embedded)
            {
                if (!m_viewport.ready())
                {
                    m_status = "Embedded viewport unavailable; disable embedding in Game settings.";
                    return;
                }
                m_viewport.reset();
                m_layout_failed = false;
                trace("Preparing visible embedded viewport.");
                refresh_ui_metrics();
                if (!m_viewport.layout(20, 168, ui_width() - 40, std::max(1, ui_height() - 236),
                                       ui_width(), ui_height(), true))
                {
                    trace("Initial embedded viewport layout refused.");
                    m_status = "Cannot prepare embedded viewport.";
                    return;
                }
                if (!native || direct)
                {
                    args.insert(args.end(), {"--parent-hwnd", m_viewport.handle_string()});
                }
                trace("Embedded viewport prepared; HWND=" + m_viewport.handle_string());
            }
            m_live.reset();
            m_live_requested.clear();
            if (!native && !direct && live_eligible())
            {
                if (!m_live.begin(m_session_dir, m_saved_groups))
                {
                    m_viewport.reset();
                    m_status = "Could not prepare a fresh live patch session.";
                    return;
                }
                const auto path = m_live.path().u8string();
                args.insert(args.end(), {"--live-session", std::string(path.begin(), path.end())});
            }
#ifdef MIPS_NATIVE_REPLAY_CLI
            if (native)
            {
                try
                {
                    if (direct)
                    {
                        const auto dest = native_folder(true) / "replay";
                        args = ps2_backend::direct_preparation_invocation(std::filesystem::current_path(),
                            direct_tools[m_direct_tool], MIPS_NATIVE_REPLAY_CLI, MIPS_NATIVE_REPLAY_COMPILER,
                            dest, args);
                        trace("Native Direct evidence: " + path_utf8(dest));
                    }
                    else
                    {
                        args = native_launch(graphical);
                    }
                }
                catch (const std::exception& error)
                {
                    m_viewport.reset();
                    m_session_embedded = false;
                    m_session_graphical = false;
                    m_live.reset();
                    m_status = error.what();
                    trace(m_status);
                    return;
                }
            }
#endif
            open_log(m_session_dir / "session.log");
            trace(m_session_embedded ? "Starting embedded session." : "Starting non-embedded session.");
            if (m_process.start(args, m_log, m_status))
            {
                trace("Supervisor started.");
                m_status = "Session running; see live log.";
                m_running = true;
                m_tab = m_session_embedded ? 1 : 4;
            }
            else
            {
                trace(m_status);
                m_live.reset();
                m_viewport.reset();
                m_session_embedded = false;
                m_session_graphical = false;
            }
        }

        void open_log(const std::filesystem::path& path)
        {
            m_log = path;
            m_log_buffer.clear();
            m_session_status.reset();
            m_log_offset = 0;
            m_log_top = 0;
            m_log_x = 0;
            m_log_follow = true;
            m_log_drag = 0;
            m_next_log = 0.0;
        }

        void update_log()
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

        void log_scrollbar(Rectangle track, int total, int page, int& offset, int axis)
        {
            const int limit = std::max(0, total - page);
            const bool horizontal = axis == 2;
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

        void draw_log(int x, int y, int width, int height)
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
                m_log_drag = 0;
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
                          total, count, m_log_top, 1);
            log_scrollbar({fx, static_cast<float>(y + height - bar),
                           static_cast<float>(width - bar), static_cast<float>(bar)},
                          m_log_buffer.width(), text_width, m_log_x, 2);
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

        launcher::c_viewport m_viewport;
        launcher::c_process m_process;
        launcher::c_live_patch_control m_live;
        std::string m_live_requested;
        launcher::s_catalogue m_catalogue;
        std::string m_python = "python.exe";
        std::string m_disc = "PS2_GAME";
        std::string m_patch = "runtime/patches";
#ifdef MIPS_NATIVE_DEFAULT_RUNNER
        std::string m_runner = MIPS_NATIVE_DEFAULT_RUNNER;
#else
        std::string m_runner = std::filesystem::exists("build/ee_game_runner.exe") ?
            "build/ee_game_runner.exe" : "build/Release/ee_game_runner.exe";
#endif
#ifdef MIPS_NATIVE_DEFAULT_BRIDGE
        std::string m_bridge = MIPS_NATIVE_DEFAULT_BRIDGE;
#else
        std::string m_bridge = "build-ee-orc/ee_orc/ee_orc_native.dll";
#endif
        std::string m_card;
        std::string m_aspect = "4:3";
        std::string m_status = "Refresh patches or launch unpatched.";
        std::string m_catalogue_disc, m_catalogue_patch;
        std::string m_saved_key, m_migration_note;
        std::vector<std::string> m_saved_groups;
        int m_patch_mode{};
        bool m_prepare_missing{};
        const std::filesystem::path m_settings_path = "runtime/raylib-launcher-settings.txt";
        const std::filesystem::path m_session_dir = std::filesystem::path("runtime/raylib-launcher") /
            std::to_string(launcher::process_id());
        const std::filesystem::path m_catalogue_path = m_session_dir / "catalogue.log";
        const std::filesystem::path m_import_path = m_session_dir / "import.log";
        const std::filesystem::path m_direct_path = m_session_dir / "direct.log";
        const std::filesystem::path m_aspect_path = m_session_dir / "aspect.mode";
        const std::filesystem::path m_deinterlace_path = m_session_dir / "deinterlace.mode";
        std::filesystem::path m_log;
        launcher::c_log_buffer m_log_buffer;
        launcher::c_session_status m_session_status;
        std::streamoff m_log_offset{};
        double m_next_log{};
        int m_log_top{};
        int m_log_x{};
        int m_log_drag{};
        float m_log_grab{};
        bool m_log_follow = true;
        int m_focus = -1;
        launcher::c_text_edit m_editor;
        std::size_t m_edit_offset{};
        bool m_edit_drag{};
        int m_selected = -1;
        int m_scroll{};
        int m_scale = 1;
        bool m_refreshing{};
        bool m_upscale{};
        int m_deinterlace{};
        int m_speed = 100;
        int m_discovery = 128;
        int m_tab{};
        bool m_idle_skip = true;
        bool m_importing{};
        bool m_embed = true;
#ifdef MIPS_NATIVE_REPLAY_CLI
        bool m_native_replay{};
        int m_native_profile{};
#endif
        bool m_session_embedded{};
        bool m_session_graphical{};
        bool m_session_direct{};
        std::string m_published_aspect;
        int m_published_deinterlace{};
        int m_direct_tool{};
        int m_direct_pending{};
        int m_direct_scroll{};
        bool m_direct_help_requested{};
        bool m_direct_structured = true;
        int m_direct_group{};
        std::array<std::vector<launcher::s_direct_option>, 3> m_direct_options;
        std::array<std::vector<std::string>, 3> m_direct_args;
        std::string m_direct_preview, m_direct_preview_key;
        std::size_t m_direct_preview_offset{};
        launcher::t_settings m_runtime_options = launcher::runtime_defaults();
        std::array<int, 2> m_runtime_scroll{};
        bool m_running{};
        bool m_launch_requested{};
        bool m_fullscreen_requested{};
        bool m_layout_failed{};
        double m_force_start = -1.0;
    };
}

int main()
{
#ifdef MIPS_NATIVE_CATALOGUE_CLI
    // Native startup only needs the workspace and source tree. The legacy
    // launcher script is not a prerequisite for native catalogue/settings
    // inspection or C++23 replay.
    if (!std::filesystem::is_regular_file("CMakeLists.txt") ||
        !std::filesystem::is_directory("r5900") ||
        !std::filesystem::is_directory("tools_r5900"))
#else
    if (!std::filesystem::is_regular_file("tools_r5900/native_launcher_backend.py"))
#endif
    {
        return 1; // Start from the repository root.
    }
    std::filesystem::create_directories("runtime");
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(1440, 900, "Native PS2 Launcher");
    initialise_fonts();
    SetWindowMinSize(launcher::s_ui_metrics::minimum_width, launcher::s_ui_metrics::minimum_height);
    launcher::size_default_window(GetWindowHandle(), GetWindowScaleDPI().x);
    SetExitKey(KEY_NULL);
    {
        c_launcher app;
        launcher::c_live_resize resize(GetWindowHandle(), [](void* context)
        {
            auto& launcher_app = *static_cast<c_launcher*>(context);
            if (GetScreenWidth() > 0 && GetScreenHeight() > 0)
            {
                launcher_app.layout_viewport();
                BeginDrawing();
                launcher_app.frame(false);
                // EndDrawing polls GLFW events. Calling it inside the
                // Win32 modal message loop would recursively pump input.
                rlDrawRenderBatchActive();
                SwapScreenBuffer();
            }
        }, &app);
        if (!resize.ready())
        {
            TraceLog(LOG_WARNING, "Launcher: live resize hook unavailable");
        }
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
            const double started = GetTime();
            app.update();
            BeginDrawing();
            app.frame();
            rlDrawRenderBatchActive();
            SwapScreenBuffer();
            // Keep drawing and polling separate. Only this outer event
            // pump may invoke the resize repaint callback.
            resize.set_polling(true);
            PollInputEvents();
            resize.set_polling(false);
            const double remaining = 1.0 / 60.0 - (GetTime() - started);
            if (remaining > 0.0)
            {
                WaitTime(remaining);
            }
        }
    }
    release_fonts();
    mips_raylib_close_window();
    return 0;
}
