#pragma once

#include "ui_detail.h"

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
#include "native_replay.h"
#include "ps2_backend/direct.h"
#include <charconv>
#include <thread>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace launcher::app_detail
{
    // Stable historical transport identifiers; native display labels are separate.
    inline constexpr const char* direct_tools[] = {"Boot session", "Game runner (Python)", "Native runner"};
    inline constexpr const char* direct_tool_labels[] = {"Boot session", "Game runner", "Native runner"};
    inline constexpr const char* patch_modes[] = {"hybrid-jit", "sparse-aot", "authenticated", "optimized"};
    inline constexpr const char* patch_mode_labels[] = {"Hybrid JIT", "Sparse AOT", "Authenticated", "Retained (legacy only)"};

    enum class e_direct_request
    {
        none,
        defaults,
        preview,
        options
    };

    enum class e_scroll_axis
    {
        none,
        vertical,
        horizontal
    };

    struct s_session_launch
    {
        bool graphical{};
        bool direct{};
        bool prepare{};
    };

    // Retain the original field order and defaults within each state group.
    struct s_output_state
    {
        std::filesystem::path path;
        launcher::c_log_buffer buffer;
        launcher::c_session_status session_status;
        std::streamoff offset{};
        double next_poll{};
        int top{};
        int x{};
        e_scroll_axis drag = e_scroll_axis::none;
        float grab{};
        bool follow = true;
    };

    struct s_published_presentation
    {
        std::string aspect;
        int deinterlace{};
    };

    class c_launcher
    {
    public:
        c_launcher();

        ~c_launcher();

        void update();

        void layout_viewport();

        void frame(bool interactive = true);

        bool active() const;

        void request_exit();

    private:
        void trace(const std::string& message) const;

        void complete_settings_import(unsigned long code);
        void complete_direct_request(unsigned long code);
        void complete_catalogue_refresh(unsigned long code);
        void complete_session(unsigned long code);

        static bool supported(const launcher::s_patch_group& group);

        bool is_selected(std::string_view name) const;

        bool verified_selection() const;

        std::string selection_error() const;

        bool live_eligible() const;

        void toggle_group(const launcher::s_patch_group& group);

        void draw_game(int width, bool idle);

        void path_edit(const char* label, std::string& value, int id, int y, int width,
                       bool idle, bool directory);

        void draw_game_view(int width, int footer);

        void draw_patches(int width, int footer, bool idle);

        void draw_performance(bool idle);

        bool runtime_enabled(const char* key) const;

        template <std::size_t N>
        void cycle_option(std::string& value, const char* const (&choices)[N])
        {
            const auto found = std::find(std::begin(choices), std::end(choices), value);
            const auto index = found == std::end(choices) ? 0u :
                (static_cast<std::size_t>(found - std::begin(choices)) + 1u) % N;
            value = choices[index];
        }

        void set_session_limits(const std::string& mode);

        void draw_runtime_options(int width, int footer, bool idle, int page);

        bool direct_preparation_selected() const;

        std::vector<std::string> direct_wrapper_options() const;

        std::filesystem::path native_folder(bool reserve) const;

        std::vector<std::string> native_direct_preview_args() const;


        std::string direct_key() const;

        std::vector<std::string> direct_runner_args(bool launch, bool help = false) const;

        void request_direct(e_direct_request action);

        void draw_direct_form(int width, int footer, bool idle);

        void draw_direct(int width, int footer, bool idle);

        static std::string path_utf8(const std::filesystem::path& path);

        bool publish_presentation(const std::filesystem::path& destination, const std::string& value);

        void update_presentation();

        void apply_settings(const launcher::t_settings& settings);

        bool save_settings() const;

        void import_settings();

        void edit(const char* label, std::string& value, int id, int y, int width, bool enabled,
                  int label_width = 170, std::string_view help = {});

        void refresh();

        void launch();

        void launch_direct(bool help);

        std::vector<std::string> native_launch(bool graphical);


        void start_session(std::vector<std::string> args, s_session_launch launch);

        void open_log(const std::filesystem::path& path);

        void update_log();

        void log_scrollbar(Rectangle track, int total, int page, int& offset, e_scroll_axis axis);

        void draw_log(int x, int y, int width, int height);

        launcher::c_viewport m_viewport;
        launcher::c_process m_process;
        launcher::c_live_patch_control m_live;
        std::string m_live_requested;
        launcher::s_catalogue m_catalogue;
        std::string m_disc = "PS2_GAME";
        std::string m_patch = "runtime/patches";
        std::string m_runner = MIPS_NATIVE_DEFAULT_RUNNER;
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
        s_output_state m_output;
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
        int m_native_profile{};
        bool m_session_embedded{};
        bool m_session_graphical{};
        bool m_session_direct{};
        s_published_presentation m_published_presentation;
        int m_direct_tool{};
        e_direct_request m_direct_pending = e_direct_request::none;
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
