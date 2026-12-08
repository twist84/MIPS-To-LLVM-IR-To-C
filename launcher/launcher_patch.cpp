#include "launcher_detail.h"
#include <fstream>
#include <sstream>

namespace launcher::app_detail
{
    using namespace launcher::ui_detail;

    bool c_launcher::supported(const launcher::s_patch_group& group)
    {
        return group.kind == "mixed" || group.kind == "executable" || group.kind == "ram";
    }

    bool c_launcher::is_selected(std::string_view name) const
    {
        return launcher::contains_name(m_saved_groups, name);
    }

    bool c_launcher::verified_selection() const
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

    std::string c_launcher::selection_error() const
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
        if (m_patch_mode == 3)
        {
            return "Retained optimized mode is legacy-only; select a supported native mode.";
        }
        return {};
    }

    bool c_launcher::live_eligible() const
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

    void c_launcher::toggle_group(const launcher::s_patch_group& group)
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

    void c_launcher::draw_patches(int width, int footer, bool idle)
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
            "Previously saved retained pair; select a native mode before launching."};
        if (button({348, 125, 220, 33}, patch_mode_labels[m_patch_mode], idle, false, mode_help[m_patch_mode]))
        {
            m_patch_mode = m_patch_mode >= 2 ? 0 : m_patch_mode + 1;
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
        if (ui_input_enabled() && CheckCollisionPointRec(ui_mouse(),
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
            if (ui_input_enabled() && hover && available && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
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
                if (!line.empty() && MeasureTextEx(ui_text_font(), next.c_str(), 16.0f, 0.0f).x >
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

    void c_launcher::complete_catalogue_refresh(unsigned long code)
    {
        std::ifstream input(m_catalogue_path);
        const auto result = code == 0 ? launcher::parse_catalogue(input) : std::nullopt;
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
            m_tab = e_launcher_tab::output;
        }
        m_refreshing = false;
    }
}
