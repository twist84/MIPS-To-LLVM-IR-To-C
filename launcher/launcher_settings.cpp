#include "launcher_detail.h"
#include <fstream>

namespace launcher::app_detail
{
    using namespace launcher::ui_detail;

    void c_launcher::apply_settings(const launcher::t_settings& settings)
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
        // Old Python paths and native_replay=0 no longer affect execution.
        m_native_profile = launcher::bounded_setting(settings, "native_profile", 0, 0, 5);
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

    bool c_launcher::save_settings() const
    {
        const auto packed = launcher::pack_names(m_saved_groups);
        if (packed.size() > 8192)
        {
            return false;
        }
        launcher::t_settings settings{
            {"disc", m_disc}, {"patch", m_patch}, {"runner", m_runner},
            {"bridge", m_bridge}, {"card", m_card}, {"aspect", m_aspect},
            {"scale", std::to_string(m_scale)}, {"upscale", std::to_string(m_upscale)},
            {"deinterlace", std::to_string(m_deinterlace)}, {"speed", std::to_string(m_speed)},
            {"discovery", std::to_string(m_discovery)}, {"idle_skip", std::to_string(m_idle_skip)},
            {"patch_key", m_saved_key}, {"patch_groups", packed},
            {"patch_mode", patch_modes[m_patch_mode]}, {"prepare_missing", std::to_string(m_prepare_missing)},
            {"embed", std::to_string(m_embed)}};
        settings.emplace("native_profile", std::to_string(m_native_profile));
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

    void c_launcher::import_settings()
    {
        m_importing = m_process.start({MIPS_NATIVE_CATALOGUE_CLI, "launcher-import-settings",
                                      ".", "runtime/ps2-launcher-settings.json"}, m_import_path, m_status);
        if (m_importing)
        {
            m_status = "Importing existing Python settings...";
        }
    }

    void c_launcher::complete_settings_import(unsigned long code)
    {
        m_importing = false;
        std::ifstream input(m_import_path);
        const auto imported = code == 0 ? launcher::read_settings(input) : std::nullopt;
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
}
