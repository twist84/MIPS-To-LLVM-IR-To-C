#include "launcher_detail.h"
#include <rlgl.h>

namespace launcher::app_detail
{
    using namespace launcher::ui_detail;

    c_launcher::c_launcher() : m_viewport(GetWindowHandle())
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

    c_launcher::~c_launcher()
    {
        if (!m_importing)
        {
            save_settings();
        }
        trace("Launcher shutdown.");
    }

    void c_launcher::update()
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

    void c_launcher::layout_viewport()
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

    bool c_launcher::active() const
    {
        return m_process.active();
    }

    void c_launcher::request_exit()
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

    void c_launcher::trace(const std::string& message) const
    {
        std::ofstream stream(m_session_dir / "launcher.log", std::ios::app);
        stream << GetTime() << " " << message << '\n';
    }

    std::string c_launcher::path_utf8(const std::filesystem::path& path)
    {
        const auto value = path.u8string();
        return std::string(value.begin(), value.end());
    }

    bool c_launcher::publish_presentation(const std::filesystem::path& destination, const std::string& value)
    {
        auto temporary = destination;
        temporary += ".tmp";
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output << value;
        output.close();
        return output && launcher::replace_file(temporary, destination);
    }

    void c_launcher::update_presentation()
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

    void c_launcher::refresh()
    {
        m_catalogue = {};
        m_selected = -1;
        m_scroll = 0;
        m_catalogue_disc = m_disc;
        m_catalogue_patch = m_patch;
        const std::vector<std::string> args{MIPS_NATIVE_CATALOGUE_CLI,
            "launcher-catalogue", m_disc, m_patch};
        m_refreshing = m_process.start(args, m_catalogue_path, m_status);
        if (m_refreshing)
        {
            m_status = "Inspecting PNACH...";
        }
    }

    void c_launcher::launch()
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
    }

    void c_launcher::launch_direct(bool help)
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
        if (direct_preparation_selected())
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
        auto args = direct_runner_args(true, help);
        args.insert(args.end(), {"--aspect", m_aspect, "--deinterlace", std::to_string(m_deinterlace),
            "--scale", std::to_string(m_scale), "--texture-upscale", m_upscale ? "2" : "0"});
        if (!help && !m_card.empty())
        {
            args.insert(args.end(), {"--memcard", m_card});
        }
        start_session(std::move(args), graphical, true);
    }

    std::vector<std::string> c_launcher::native_launch(bool graphical)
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

    void c_launcher::start_session(std::vector<std::string> args, bool graphical, bool direct, bool prepare)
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
            if (direct)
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
            if (direct)
            {
                args.insert(args.end(), {"--parent-hwnd", m_viewport.handle_string()});
            }
            trace("Embedded viewport prepared; HWND=" + m_viewport.handle_string());
        }
        m_live.reset();
        m_live_requested.clear();
        if (prepare)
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
}
