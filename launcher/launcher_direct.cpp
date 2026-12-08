#include "launcher_detail.h"
#include "path_text.h"
#include <exception>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace launcher::app_detail
{
    using namespace launcher::ui_detail;

    bool c_launcher::direct_preparation_selected() const
    {
        return m_direct.tool != 2;
    }

    std::vector<std::string> c_launcher::direct_wrapper_options() const
    {
        std::vector<std::string> args;
        for (const auto& value : m_direct.arguments[static_cast<std::size_t>(m_direct.tool)])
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

    std::filesystem::path c_launcher::native_folder(bool reserve) const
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

    std::vector<std::string> c_launcher::native_direct_preview_args() const
    {
        auto options = direct_wrapper_options();
        const bool graphical = launcher::contains_name(
            m_direct.arguments[static_cast<std::size_t>(m_direct.tool)], "--gs-webgpu-window");
        if (graphical)
        {
            options.insert(options.end(), {"--aspect-file", native_path_utf8(m_aspect_path),
                "--deinterlace-file", native_path_utf8(m_deinterlace_path)});
            if (m_embed && m_viewport.ready())
            {
                options.insert(options.end(), {"--parent-hwnd", m_viewport.handle_string()});
            }
        }
        std::vector<std::string> args{MIPS_NATIVE_CATALOGUE_CLI, "direct-preparation-preview",
            ".", direct_tools[m_direct.tool], MIPS_NATIVE_REPLAY_CLI, MIPS_NATIVE_REPLAY_COMPILER,
            native_path_utf8(native_folder(false) / "replay")};
        args.insert(args.end(), options.begin(), options.end());
        return args;
    }

    std::string c_launcher::direct_key() const
    {
        return m_runner + "\n" + std::to_string(m_direct.tool) + "\n" +
            std::to_string(m_embed) + "\n" +
            launcher::pack_names(direct_wrapper_options());
    }

    std::vector<std::string> c_launcher::direct_runner_args(bool launch, bool help) const
    {
        std::vector<std::string> args{MIPS_NATIVE_CATALOGUE_CLI,
            launch ? "direct-runner-launch" : "direct-runner-preview", ".", m_runner};
        if (launch)
        {
            args.push_back(native_path_utf8(m_session_dir));
        }
        if (help)
        {
            args.push_back("--direct-help");
        }
        else
        {
            for (const auto& value : m_direct.arguments[static_cast<std::size_t>(m_direct.tool)])
            {
                if (!value.empty())
                {
                    args.push_back("--direct-arg=" + value);
                }
            }
        }
        return args;
    }

    void c_launcher::request_direct(e_direct_request action)
    {
        if (action == e_direct_request::preview && direct_preparation_selected())
        {
            try
            {
                if (m_process.start(native_direct_preview_args(), m_direct_path, m_status))
                {
                    m_direct.pending = action;
                    m_status = "Building native Direct invocation...";
                }
            }
            catch (const std::exception& error)
            {
                m_status = error.what();
            }
            return;
        }
        const auto args = action == e_direct_request::options ? std::vector<std::string>{
            MIPS_NATIVE_CATALOGUE_CLI, "direct-options", direct_tools[m_direct.tool]} :
            action == e_direct_request::defaults ? std::vector<std::string>{MIPS_NATIVE_CATALOGUE_CLI,
                "direct-defaults", ".", m_disc, direct_tools[m_direct.tool]} :
            direct_runner_args(false);
        if (m_process.start(args, m_direct_path, m_status))
        {
            m_direct.pending = action;
            m_status = action == e_direct_request::defaults ? "Resolving Direct defaults..." :
                action == e_direct_request::options ? "Loading Direct options..." : "Building Direct invocation...";
        }
    }

    void c_launcher::draw_direct_form(int width, int footer, bool idle)
    {
        const auto tool = static_cast<std::size_t>(m_direct.tool);
        const auto& options = m_direct.options[tool];
        auto& args = m_direct.arguments[tool];
        if (options.empty())
        {
            draw_text("Load the option metadata to edit this tool.", 20, 215, 16, muted);
            if (button({20, 246, 190, 32}, "Load options", idle))
            {
                request_direct(e_direct_request::options);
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
        m_direct.group = std::clamp(m_direct.group, 0, static_cast<int>(groups.size()) - 1);
        if (button({190, 168, 32, 30}, "<", true, false, "Previous option group."))
        {
            m_direct.group = (m_direct.group + static_cast<int>(groups.size()) - 1) % static_cast<int>(groups.size());
            m_direct.scroll = 0;
            m_focus = -1;
        }
        if (button({228, 168, 174, 30}, groups[static_cast<std::size_t>(m_direct.group)].c_str(),
                   true, false, "Next option group."))
        {
            m_direct.group = (m_direct.group + 1) % static_cast<int>(groups.size());
            m_direct.scroll = 0;
            m_focus = -1;
        }
        const auto error = launcher::direct_form_error(options, args);
        clipped_text(error.empty() ? "Blank options are omitted." : error,
                     412, 175, width - 605, 24, 16, muted);
        struct s_row { std::size_t option, occurrence; };
        std::vector<s_row> rows;
        for (std::size_t i = 0; i < options.size(); ++i)
        {
            if (options[i].group == groups[static_cast<std::size_t>(m_direct.group)])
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
        if (ui_input_enabled() && CheckCollisionPointRec(ui_mouse(),
            {20, static_cast<float>(top), static_cast<float>(width - 40), static_cast<float>(footer - 88 - top)}))
        {
            const int wheel = static_cast<int>(GetMouseWheelMove());
            if (wheel)
            {
                m_direct.scroll -= wheel;
                m_focus = -1;
            }
        }
        if (button({static_cast<float>(width - 92), 168, 32, 30}, "-",
                   m_direct.scroll > 0, false, "Scroll up through the current group."))
        {
            --m_direct.scroll;
            m_focus = -1;
        }
        if (button({static_cast<float>(width - 54), 168, 32, 30}, "+",
                   m_direct.scroll < maximum, false, "Scroll down through the current group."))
        {
            ++m_direct.scroll;
            m_focus = -1;
        }
        m_direct.scroll = std::clamp(m_direct.scroll, 0, maximum);
        const auto row_count = std::to_string(m_direct.scroll + 1) + "-" +
            std::to_string(std::min(static_cast<int>(rows.size()), m_direct.scroll + visible)) +
            "/" + std::to_string(rows.size());
        clipped_text(row_count, width - 185, 175, 86, 24, 16, muted);
        for (int row = m_direct.scroll; row < std::min(static_cast<int>(rows.size()), m_direct.scroll + visible); ++row)
        {
            const auto entry = rows[static_cast<std::size_t>(row)];
            const auto& option = options[entry.option];
            const auto& positions = projection->rows[entry.option];
            const bool present = entry.occurrence < positions.size();
            const int y = top + (row - m_direct.scroll) * 36;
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
                m_direct.preview.clear();
                break; // Reproject the modified argv next frame.
            }
        }
    }

    void c_launcher::draw_direct(int width, int footer, bool idle)
    {
        draw_text("Direct command", 20, 125, 22, ink);
        const char* tool_label = direct_tool_labels[m_direct.tool];
        if (button({240, 125, 220, 32}, tool_label, idle, false, "Cycle native Direct Boot, Game preparation and raw runner tools."))
        {
            m_direct.tool = (m_direct.tool + 1) % 3;
            m_direct.group = 0;
            m_direct.scroll = 0;
            if (m_direct.structured && m_direct.options[static_cast<std::size_t>(m_direct.tool)].empty())
            {
                request_direct(e_direct_request::options);
            }
            m_focus = -1;
            m_direct.preview.clear();
        }
        if (button({468, 125, 135, 32}, "Load defaults", idle, false, "Replace the current tool arguments with resolved launch defaults."))
        {
            request_direct(e_direct_request::defaults);
        }
        if (button({611, 125, 115, 32}, "Tool help", idle, false, "Run the selected tool with --help; view its output in Output."))
        {
            m_direct.help_requested = true;
        }
        if (button({734, 125, 110, 32}, "Preview", idle, false, "Resolve the exact command without launching the game."))
        {
            request_direct(e_direct_request::preview);
        }
        const bool preview = !m_direct.preview.empty() && m_direct.preview_key == direct_key();
        if (button({852, 125, 108, 32}, "Copy", idle && preview, false, "Copy the current resolved command to the clipboard."))
        {
            SetClipboardText(m_direct.preview.c_str());
            m_status = "Direct invocation copied.";
        }
        auto& args = m_direct.arguments[static_cast<std::size_t>(m_direct.tool)];
        if (button({20, 168, 160, 30}, m_direct.structured ? "View: Form" : "View: Literal argv",
                   idle, m_direct.structured, "Switch between structured options and exact argv."))
        {
            m_direct.structured = !m_direct.structured;
            m_direct.scroll = 0;
            m_focus = -1;
            if (m_direct.structured && m_direct.options[static_cast<std::size_t>(m_direct.tool)].empty())
            {
                request_direct(e_direct_request::options);
            }
        }
        if (m_direct.structured)
        {
            draw_direct_form(width, footer, idle && !m_process.active());
        }
        else
        {
            if (button({190, 168, 125, 30}, "Add argument", idle && args.size() < 256, false, "Append one literal argv element."))
            {
                args.emplace_back();
                m_direct.scroll = static_cast<int>(args.size());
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
            if (ui_input_enabled() && CheckCollisionPointRec(ui_mouse(),
                {20, static_cast<float>(top), static_cast<float>(width - 40), static_cast<float>(preview_y - top)}))
            {
                const int wheel = static_cast<int>(GetMouseWheelMove());
                if (wheel)
                {
                    m_direct.scroll -= wheel;
                    m_focus = -1;
                }
            }
            m_direct.scroll = std::clamp(m_direct.scroll, 0, maximum);
            for (int i = m_direct.scroll; i < std::min(count, m_direct.scroll + visible); ++i)
            {
                const int y = top + (i - m_direct.scroll) * 36;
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
            const auto end = m_direct.preview.size();
            m_direct.preview_offset = std::min(m_direct.preview_offset, end);
            if (button({static_cast<float>(width - 118), static_cast<float>(preview_y + 28), 42, 30},
                       "<", m_direct.preview_offset > 0))
            {
                auto offset = m_direct.preview_offset > 48 ? m_direct.preview_offset - 48 : 0;
                while (offset > 0 && offset < end &&
                       (static_cast<unsigned char>(m_direct.preview[offset]) & 0xc0u) == 0x80u)
                {
                    --offset;
                }
                m_direct.preview_offset = offset;
            }
            if (button({static_cast<float>(width - 70), static_cast<float>(preview_y + 28), 42, 30},
                       ">", m_direct.preview_offset < end))
            {
                auto offset = std::min(end, m_direct.preview_offset + 48);
                while (offset < end &&
                       (static_cast<unsigned char>(m_direct.preview[offset]) & 0xc0u) == 0x80u)
                {
                    ++offset;
                }
                m_direct.preview_offset = offset;
            }
            clipped_text(m_direct.preview.substr(m_direct.preview_offset), 28, preview_y + 33,
                         width - 158, 25, 16, ink);
        }
    }

    void c_launcher::complete_direct_request(unsigned long code)
    {
        std::ifstream input(m_direct_path, std::ios::binary);
        const auto result = code == 0 ? launcher::parse_direct_transport(input) : std::nullopt;
        if (result && m_direct.pending == e_direct_request::defaults)
        {
            m_direct.arguments[static_cast<std::size_t>(m_direct.tool)] = *result;
            m_direct.scroll = 0;
            m_direct.preview.clear();
            m_status = "Direct defaults loaded.";
        }
        else if (result && m_direct.pending == e_direct_request::options)
        {
            if (const auto options = launcher::parse_direct_options(*result))
            {
                m_direct.options[static_cast<std::size_t>(m_direct.tool)] = *options;
                m_status = "Structured Direct options loaded.";
            }
            else
            {
                m_status = "Invalid Direct option metadata; use Literal argv.";
                m_direct.structured = false;
            }
        }
        else if (result && m_direct.pending == e_direct_request::preview && result->size() == 1)
        {
            m_direct.preview = result->front();
            m_direct.preview_key = direct_key();
            m_direct.preview_offset = 0;
            m_status = "Direct invocation ready to copy.";
        }
        else
        {
            open_log(m_direct_path);
            m_tab = e_launcher_tab::output;
            m_status = "Direct request refused; see Output.";
            if (m_direct.pending == e_direct_request::options)
            {
                m_direct.structured = false;
            }
        }
        m_direct.pending = e_direct_request::none;
    }
}
