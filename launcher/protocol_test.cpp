#include "protocol.h"
#include "settings.h"
#include "direct_settings.h"
#include "path_text.h"
#include "log_buffer.h"
#include "live_patch_control.h"
#include "runtime_settings.h"
#include "hover_tip.h"
#include "text_edit.h"
#include "session_status.h"
#include "window_settings.h"
#include "direct_options.h"
#include "ui_metrics.h"
#ifdef MIPS_TEST_NATIVE_REPLAY
#include "native_replay.h"
#endif

#include <iostream>

int main()
{
    using namespace launcher;
    const std::string key = std::string(64, 'a') + ":" + std::string(64, 'b');
    const std::string header = "MIPS_PATCH_CATALOGUE_V3\n" + key + "\n";
    const std::string row = "54657374\tmixed\t198\t21:9\t414243\t1\t353a4f74686572\t1\n";
    std::istringstream valid(header + row + "END\n");
    const auto catalogue = parse_catalogue(valid);
    if (!catalogue || catalogue->key != key || catalogue->groups.size() != 1 ||
        catalogue->groups[0].name != "Test" || catalogue->groups[0].writes != 198 ||
        catalogue->groups[0].description != "ABC" || !catalogue->groups[0].boot || !catalogue->groups[0].restart_only ||
        !contains_name(catalogue->groups[0].incompatible, "Other") ||
        quote_argument(L"") != L"\"\"" ||
        quote_argument(L"a b") != L"\"a b\"" ||
        quote_argument(L"a\\") != L"\"a\\\\\"" ||
        quote_argument(L"a\"b") != L"\"a\\\"b\"")
    {
        std::cerr << "Valid catalogue or argument quoting failed\n";
        return 1;
    }
    for (const auto& bad : {header + row, header + row + row + "END\n",
                            header + "00\tmixed\t1\t4:3\t\nEND\n",
                            header + row + "END\nextra\n"})
    {
        std::istringstream input(bad);
        if (parse_catalogue(input))
        {
            std::cerr << "Malformed catalogue accepted\n";
            return 1;
        }
    }
    const std::vector<std::string> names{"First: group", "Second / group"};
    const auto unpacked = unpack_names(pack_names(names));
    if (!unpacked || *unpacked != names || unpack_names("1:a1:a") ||
        unpack_names("4:abc") || unpack_names("0:") || unpack_names("x:a"))
    {
        return 1;
    }
    const std::string live_header = "MIPS_LIVE_GROUPS_V1\n3\n";
    const std::string live_rows = "41\t1\texecutable\t4f4b\n42\t2\tram\t\n43\t0\tram\t\n";
    std::istringstream live(live_header + live_rows + "END\n");
    const auto live_catalogue = parse_live_catalogue(live, {"A", "B", "C"});
    std::istringstream ack("3\n"), bad_ack("3"), too_large("4294967296\n");
    if (!live_catalogue || live_catalogue->allowed != 3 ||
        live_catalogue->groups.at("C").bit != 0 || read_live_ack(ack) != 3 ||
        read_live_ack(bad_ack) || read_live_ack(too_large))
    {
        return 1;
    }
    for (const auto& bad : {live_header + "41\t1\texecutable\t\n42\t1\tram\t\n43\t0\tram\t\nEND\n",
                            live_header + live_rows + "END\nextra\n",
                            live_header + live_rows + "44\t0\tram\t\nEND\n"})
    {
        std::istringstream input(bad);
        if (parse_live_catalogue(input, {"A", "B", "C"}))
        {
            return 1;
        }
    }
    const std::vector<std::string> argv{"--trace", "--trace", "", "C:\\Games\\Test"};
    const auto restored_argv = unpack_names(pack_names(argv), false, false);
    std::istringstream direct("MIPS_DIRECT_ARGV_V1\r\n2d2d7472616365\r\nEND\r\n");
    const auto direct_argv = parse_direct_transport(direct);
    if (!restored_argv || *restored_argv != argv || !direct_argv ||
        *direct_argv != std::vector<std::string>{"--trace"})
    {
        return 1;
    }
    const t_settings saved{{"disc", "C:\\Games\\Test"}, {"scale", "4"}, {"empty", ""}};
    std::stringstream settings;
    write_settings(settings, saved);
    const auto restored = read_settings(settings);
    if (!restored || *restored != saved ||
        bounded_setting(*restored, "scale", 1, 1, 4) != 4 ||
        bounded_setting(*restored, "scale", 1, 1, 3) != 1)
    {
        return 1;
    }
    std::istringstream duplicate("MIPS_LAUNCHER_SETTINGS_V1\nscale\t34\nscale\t31\nEND\n");
    if (read_settings(duplicate))
    {
        return 1;
    }
    const auto runtime = restore_runtime_settings({{"session_mode", "Quick probe"},
        {"runtime_trace_ipu", "1"}, {"window", "invalid"}, {"pad_profile", "unknown"}});
    if (runtime.at("session_mode") != "Quick probe" || runtime.at("runtime_trace_ipu") != "1" ||
        runtime.at("window") != "1" || runtime.at("pad_profile") != "Neutral")
    {
        return 1;
    }
    for (const auto& option : runtime_options)
    {
        if (std::string_view(option.help).empty())
        {
            return 1;
        }
    }
    c_hover_tip tip;
    tip.begin_frame();
    tip.offer("first", "Help", 1.0);
    if (!tip.visible(1.5).empty())
    {
        return 1;
    }
    tip.begin_frame();
    tip.offer("first", "Help", 2.0);
    if (tip.visible(2.0) != "Help")
    {
        return 1;
    }
    tip.begin_frame();
    tip.offer("second", "Other", 2.1);
    if (!tip.visible(2.1).empty())
    {
        return 1;
    }
    tip.begin_frame();
    if (!tip.visible(3.0).empty())
    {
        return 1;
    }
    tip.offer("second", "Other", 3.0);
    if (!tip.visible(3.0).empty())
    {
        return 1;
    }
    c_text_edit editor;
    std::string field = "a\xc3\xa9" "b";
    editor.move(field, field.size());
    editor.horizontal(field, false, false);
    editor.erase(field, false);
    if (field != "ab" || editor.caret() != 1)
    {
        return 1;
    }
    editor.select_all(field);
    if (field != "ab" || editor.replace(field, "bad\nline") ||
        !editor.replace(field, "test") || field != "test")
    {
        return 1;
    }
    editor.move(field, 1);
    editor.horizontal(field, true, true);
    if (editor.first() != 1 || editor.last() != 2 ||
        !editor.replace(field, "X") || field != "tXst")
    {
        return 1;
    }
    editor.move(field, 0);
    editor.erase(field, true);
    if (field != "Xst" || editor.caret() != 0)
    {
        return 1;
    }
    editor.select_all(field);
    if (editor.replace(field, std::string(8193, 'x')) || field != "Xst")
    {
        return 1;
    }
    c_session_status session;
    session.reset();
    session.observe("=== Expansion pass 1/8 (up to 128 new functions) ===", 0.0);
    session.observe("LLVM IR [20/100] 20.0%", 0.0);
    if (session.stage() != "Expansion pass 1/8" || session.detail() != "LLVM IR [20/100] 20.0%")
    {
        return 1;
    }
    session.observe("=== Final traced replay: boot.log ===", 1.0);
    session.observe("EE speed: 52% actual / Unlimited", 2.0);
    if (session.speed(3.0) != "52% actual / Unlimited" || !session.speed(8.0).empty())
    {
        return 1;
    }
    session.observe("EE speed: 100% actual / 100% target", 9.0);
    if (session.speed(9.0) != "100% actual / 100% target")
    {
        return 1;
    }
    session.observe("live cache-miss: PC=0x1234, request=1", 10.0);
    if (!session.speed(10.0).empty() || session.stage() != "Resolving guest cache miss")
    {
        return 1;
    }
    session.observe("EE sampled speed: 48%", 11.0);
    session.observe("EE speed: 45% actual / bogus", 12.0);
    if (session.speed(12.0) != "48% estimated" || !session.speed(24.0).empty())
    {
        return 1;
    }
    session.reset();
    if (!session.speed(12.0).empty())
    {
        return 1;
    }
    for (const std::string_view stage : {"Inspecting disc and shared IR", "Authenticating existing guest IR",
            "Recompiling guest IR", "Authenticating native generation", "Compiling and linking native generation",
            "Native library ready", "Preparing authenticated patch selection", "Executing guest", "Finishing session"})
    {
        session.observe("Native backend: " + std::string(stage), 13.0);
        if (session.stage() != stage || !session.speed(13.0).empty())
        {
            return 1;
        }
    }
    session.observe("Native backend: unrecognized", 13.0);
    if (session.stage() != "Finishing session")
    {
        return 1;
    }
#ifdef MIPS_TEST_NATIVE_REPLAY
    {
        const auto root = std::filesystem::absolute("native launch test");
        s_native_launch launch;
        launch.cli = root / "backend.exe";
        launch.workspace = root;
        launch.disc = root / "Disc folder";
        launch.recompiler = root / "ee_recomp.exe";
        launch.compiler = root / "clang++.exe";
        launch.runner = root / "ee_game_runner.exe";
        launch.session = root / "fresh replay";
        launch.settings = root / "settings.json";
        launch.profile = 5;
        launch.workers = 4;
        launch.miss_budget = 128;
        launch.runner_hash = std::string(64, 'a');
        const auto args = native_replay_arguments(launch);
        if (args.size() != 15 || args[1] != "run-disc-session-stream" ||
            args[3] != native_path_utf8(launch.disc) || args[5] != native_path_utf8(root / "r5900") ||
            args[6] != native_path_utf8(root / "tools_r5900") || args[8] != "5" || args[9] != "4" ||
            args[11] != launch.runner_hash || args[12] != native_path_utf8(launch.session) ||
            args[13] != native_path_utf8(launch.settings) || args[14] != "128")
        {
            return 1;
        }
        bool refused = false;
        launch.workers = 65;
        try
        {
            (void)native_replay_arguments(launch);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        if (!refused)
        {
            return 1;
        }
    }
#endif
    // Native path is initially absent; the backend, not the GUI, owns
    // creation. No toggle until the actual initial acknowledgement.
    {
        const auto parent = std::filesystem::absolute("native-live-protocol-test");
        if (!std::filesystem::create_directory(parent))
        {
            return 1;
        }
        struct s_cleanup
        {
            std::filesystem::path path;
            ~s_cleanup()
            {
                std::error_code error;
                std::filesystem::remove_all(path, error);
            }
        } cleanup{parent};
        c_live_patch_control control;
        const auto path = parent / "replay/live";
        if (!control.await_native(path, {"A", "B", "C"}) || std::filesystem::exists(path) ||
            control.can_toggle("A"))
        {
            return 1;
        }
        control.poll();
        std::filesystem::create_directories(path / "control");
        {
            std::ofstream output(path / "native-groups.txt", std::ios::binary);
            output << live_header << live_rows << "END\n";
        }
        control.poll();
        if (control.can_toggle("A"))
        {
            return 1;
        }
        {
            std::ofstream output(path / "control/ack-0.txt", std::ios::binary);
            output << "3\n";
        }
        control.poll();
        if (!control.can_toggle("A") || !control.checked("A") || control.can_toggle("C"))
        {
            return 1;
        }
        control.request("A");
        std::ifstream request(path / "control/request-1.txt", std::ios::binary);
        if (read_live_ack(request) != 2 || control.can_toggle("A") || !control.checked("A"))
        {
            return 1;
        }
        request.close();
        {
            std::ofstream output(path / "control/ack-1.txt", std::ios::binary);
            output << "2\n";
        }
        control.poll();
        if (control.checked("A") || !control.checked("B") || !control.can_toggle("A") ||
            control.await_native(path, {"A", "B", "C"}))
        {
            return 1;
        }
    }
    t_settings window_settings;
    save_window_settings(window_settings, {-1920, 40, 1440, 900, true});
    const auto placement = restore_window_settings(window_settings);
    if (!placement || placement->x != -1920 || placement->y != 40 ||
        placement->width != 1440 || placement->height != 900 || !placement->maximized ||
        restore_window_settings({}))
    {
        return 1;
    }
    window_settings["window_width"] = "99999999";
    if (restore_window_settings(window_settings))
    {
        return 1;
    }
    const auto metadata = parse_direct_options({"MIPS_DIRECT_OPTIONS_V1",
        pack_names({"Inputs", "elf", "positional", "", "ELF path", ""}),
        pack_names({"Inputs", "library", "positional", "", "DLL path", ""}),
        pack_names({"Runtime", "--trace", "flag", "", "Trace", ""}),
        pack_names({"Runtime", "--iop-irx", "repeat", "", "IRX", ""}),
        pack_names({"Runtime", "--mode", "value", "a", "Mode", pack_names({"a", "b"})})});
    if (!metadata || metadata->size() != 5 ||
        parse_direct_options({"MIPS_DIRECT_OPTIONS_V1", "bad"}))
    {
        return 1;
    }
    std::vector<std::string> form{"--custom=foo"};
    if (change_direct_value(form, *metadata, 1, 0, "lib.dll") ||
        !change_direct_value(form, *metadata, 0, 0, "game.elf") ||
        !change_direct_value(form, *metadata, 1, 0, "lib.dll") ||
        !change_direct_value(form, *metadata, 2, 0, {}) ||
        !change_direct_value(form, *metadata, 3, 0, "a.irx") ||
        !change_direct_value(form, *metadata, 3, 1, "b.irx") ||
        !change_direct_value(form, *metadata, 4, 0, "b") ||
        !direct_form_error(*metadata, form).empty())
    {
        return 1;
    }
    if (form != std::vector<std::string>{"game.elf", "lib.dll", "--custom=foo", "--trace",
        "--iop-irx=a.irx", "--iop-irx=b.irx", "--mode=b"} ||
        change_direct_value(form, *metadata, 0, 0, {}, true) ||
        !change_direct_value(form, *metadata, 3, 0, {}, true) ||
        !change_direct_value(form, *metadata, 2, 0, {}, true) ||
        project_direct(*metadata, {"game.elf", "lib.dll", "--mode", "b"}) ||
        project_direct(*metadata, {"game.elf", "lib.dll", "--trace", "--trace"}) ||
        project_direct(*metadata, {"game.elf", "lib.dll", "--"}) ||
        form != std::vector<std::string>{"game.elf", "lib.dll", "--custom=foo", "--iop-irx=b.irx", "--mode=b"})
    {
        return 1;
    }
    t_direct_arguments saved_arguments;
    saved_arguments[0] = {"", "--trace", "--trace", "\xc3\xa9"};
    saved_arguments[1] = std::vector<std::string>(256, "");
    saved_arguments[2] = {std::string(8187, 'x')};
    t_settings direct_saved;
    if (!append_direct_arguments(direct_saved, saved_arguments) ||
        direct_saved.at("direct_argv_2").size() != 8192)
    {
        return 1;
    }
    t_direct_arguments restored_arguments;
    restore_direct_arguments(direct_saved, restored_arguments);
    if (restored_arguments != saved_arguments)
    {
        return 1;
    }
    direct_saved["direct_argv_0"] = "3:x";
    direct_saved["direct_argv_1"] = pack_names(std::vector<std::string>(257, ""));
    direct_saved.erase("direct_argv_2");
    restore_direct_arguments(direct_saved, restored_arguments);
    if (!restored_arguments[0].empty() || !restored_arguments[1].empty() ||
        !restored_arguments[2].empty())
    {
        return 1;
    }
    saved_arguments[2].front().push_back('x');
    t_settings oversized_arguments;
    if (append_direct_arguments(oversized_arguments, saved_arguments) ||
        oversized_arguments.contains("direct_argv_2"))
    {
        return 1;
    }
    const auto unicode_path = std::filesystem::path(u8"relative/\u00e9-\u65e5");
    const auto path_bytes = unicode_path.u8string();
    if (native_path_utf8(unicode_path) != std::string(path_bytes.begin(), path_bytes.end()))
    {
        return 1;
    }
    const auto normal = s_ui_metrics::from_window(1440, 900, 1.0f);
    const auto high = s_ui_metrics::from_window(2880, 1800, 2.0f);
    const auto constrained = s_ui_metrics::from_window(1280, 800, 2.0f);
    if (normal.scale != 1.0f || normal.width != 1440 ||
        high.scale != 2.0f || high.width != 1440 || high.height != 900 ||
        high.pixel(168.0f) != 336 || high.logical(336.0f) != 168.0f ||
        constrained.width < s_ui_metrics::minimum_width ||
        constrained.height < s_ui_metrics::minimum_height ||
        constrained.scale >= 2.0f)
    {
        return 1;
    }
    c_log_buffer log(3);
    const auto measure = [](const std::string& line) { return static_cast<int>(line.size()); };
    log.append("first\r", measure);
    log.append("\nsecond\nthird", measure);
    if (log.lines().size() != 2 || log.lines().front().text != "first" || log.width() != 6)
    {
        return 1;
    }
    log.append("\n4\n5\n", measure);
    if (log.lines().size() != 3 || log.lines().front().text != "third" ||
        log.discarded() != 2 || log.width() != 5)
    {
        return 1;
    }
    log.append("unterminated", measure);
    log.finish(measure);
    log.finish(measure);
    if (log.lines().back().text != "unterminated" || log.discarded() != 3)
    {
        return 1;
    }
    log.clear();
    log.append(std::string(20000, 'x') + "\nnext\n", measure);
    if (log.lines().size() != 2 || log.lines().back().text != "next" ||
        !log.lines().front().text.ends_with(" [display line truncated]"))
    {
        return 1;
    }
    return 0;
}
