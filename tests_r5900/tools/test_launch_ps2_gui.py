#!/usr/bin/env python3
"""Headless regression tests for live cache-miss controls in the Windows GUI.

No Tk window is created, so this also runs on Linux CI.
"""
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
from types import ModuleType, SimpleNamespace


# CI uses a minimal Python installation without the optional Tk package.
# Only the pure argument/settings logic is exercised: no GUI is created.
# Provide import-time stubs when Tk is absent, leaving a real installed
# tkinter module completely untouched on Windows developer machines.
try:
    import tkinter
except ImportError:
    tkinter = ModuleType("tkinter")
    tkinter.__path__ = []
    for module_name in ("ttk", "filedialog", "messagebox"):
        module = ModuleType("tkinter." + module_name)
        setattr(tkinter, module_name, module)
        sys.modules["tkinter." + module_name] = module
    tkinter.ttk.Frame = type("Frame", (), {})
    sys.modules["tkinter"] = tkinter


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
SPEC = importlib.util.spec_from_file_location(
    "launch_ps2_gui", ROOT / "tools_r5900" / "launch_ps2_gui.py"
)
GUI = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(GUI)

from ps2_direct_options import TOOL_OPTIONS, tool_arguments


class c_fake_variable:
    def __init__(self, value):
        self.m_value = value

    def get(self):
        return self.m_value

    def set(self, value):
        self.m_value = value


def gui_values(settings):
    return {
        label: settings["numeric"][key]
        for label, (key, _, _) in GUI.NUMERIC_SETTINGS.items()
    }


def test_defaults_and_compatibility():
    defaults = GUI.default_settings()
    assert defaults["cache_miss_resume"] is True
    assert defaults["precompile_all"] is True
    assert defaults["fast_overlays"] is True
    assert defaults["numeric"]["EMIT_JOBS"] == ""
    assert defaults["diagnostics"] == {label: "" for label in GUI.DIAGNOSTIC_SETTINGS}
    assert defaults["embed_game_window"] is True
    assert defaults["display_aspect"] == "4:3 (PS2)"
    assert defaults["deinterlace"] == "Automatic"
    assert list(GUI.DEINTERLACE_MODES.values()) == [str(i) for i in range(10)]
    assert GUI.NUMERIC_SETTINGS["Functions per expansion"][2] == 1024
    with tempfile.TemporaryDirectory() as temporary:
        settings_path = Path(temporary) / "launcher-settings.json"
        # Old GUI settings do not contain the new key. Migration must
        # default to live state-preserving resume rather than legacy replay.
        old = {key: value for key, value in defaults.items()
               if key not in ("cache_miss_resume", "precompile_all", "fast_overlays")}
        old["numeric"] = dict(old["numeric"])
        old["numeric"].pop("MAX_EXPANSION_DISPATCHES")
        old["numeric"].pop("MAX_REPLAY_DISPATCHES")
        old["numeric"]["MAX_DISPATCHES"] = "40000000"
        settings_path.write_text(json.dumps(old), encoding="utf-8")
        restored, warning = GUI.load_settings(settings_path)
        assert not warning and restored["cache_miss_resume"] is True
        assert restored["precompile_all"] is True
        assert restored["fast_overlays"] is True
        assert restored["numeric"]["MAX_EXPANSION_DISPATCHES"] == "40000000"
        assert restored["numeric"]["MAX_REPLAY_DISPATCHES"] == "40000000"
        restored["numeric"]["MAX_REPLAY_DISPATCHES"] = "80000000"
        assert all(not value for value in restored["diagnostics"].values())
        restored["diagnostics"]["Trace guest stores"] = "0x0044081c"
        restored["cache_miss_resume"] = False
        restored["precompile_all"] = False
        restored["fast_overlays"] = False
        restored["numeric"]["EXPANSION_PER_PASS"] = "1024"
        GUI.save_settings(settings_path, restored)
        again, warning = GUI.load_settings(settings_path)
        assert not warning and again["cache_miss_resume"] is False
        assert again["precompile_all"] is False
        assert again["fast_overlays"] is False
        assert again["diagnostics"]["Trace guest stores"] == "0x0044081c"
        assert again["numeric"]["EXPANSION_PER_PASS"] == "1024"
        assert again["numeric"]["MAX_EXPANSION_DISPATCHES"] == "40000000"
        assert again["numeric"]["MAX_REPLAY_DISPATCHES"] == "80000000"


def test_launcher_flags_and_bounds():
    values = gui_values(GUI.default_settings())
    for mode in ("Full replay", "Automatic", "Quick probe"):
        args, env = GUI.launcher_options(
            mode, "Neutral", False, True, True, values
        )
        assert "--replay-after-expand" not in args
        assert "--live-full-relink" not in args
        assert env["PRECOMPILE_ALL"] == "1"
        assert env["EXPANSION_PER_PASS"] == "128"
        args, env = GUI.launcher_options(
            mode, "Neutral", False, True, True, values,
            resume_on_cache_miss=False
        )
        assert args.count("--replay-after-expand") == 1
    for mode in ("Matched neutral/Cross", "Recover translation cache"):
        args, env = GUI.launcher_options(
            mode, "Neutral", False, False, False, values,
            resume_on_cache_miss=False,
            precompile_all=False, fast_overlays=False,
        )
        assert "--replay-after-expand" not in args
        assert "--live-full-relink" not in args
        assert "PRECOMPILE_ALL" not in env

    for mode in ("Full replay", "Automatic", "Quick probe"):
        args, env = GUI.launcher_options(
            mode, "Neutral", False, False, False, values,
            precompile_all=False, fast_overlays=False,
        )
        assert "--live-full-relink" in args
        assert "--replay-after-expand" not in args
        assert env["PRECOMPILE_ALL"] == "0"
        args, _ = GUI.launcher_options(
            mode, "Neutral", False, False, False, values,
            resume_on_cache_miss=False, fast_overlays=False,
        )
        assert "--live-full-relink" not in args
        assert "--replay-after-expand" in args

    values["Expansion dispatch limit"] = "20000000"
    values["Replay dispatch limit"] = "80000000"
    _, env = GUI.launcher_options("Full replay", "Neutral", False, True, True, values)
    assert env["MAX_EXPANSION_DISPATCHES"] == "20000000"
    assert env["MAX_REPLAY_DISPATCHES"] == "80000000"
    assert "MAX_DISPATCHES" not in env
    values["Functions per expansion"] = "1024"
    args, env = GUI.launcher_options(
        "Full replay", "Neutral", False, True, True, values,
        resume_on_cache_miss=False
    )
    assert env["EXPANSION_PER_PASS"] == "1024"
    values["Functions per expansion"] = "1025"
    try:
        GUI.launcher_options("Full replay", "Neutral", False, True, True,
                             values)
    except ValueError as error:
        assert "Functions per expansion must be 1–1024" in str(error)
    else:
        raise AssertionError("accepted an expansion count above 1024")


def test_diagnostic_validation():
    values = gui_values(GUI.default_settings())
    target = {
        "Watch guest word": "0x0044081c",
        "Trace guest stores": "0x0044081C",
        "Trace V0 writes": "0x00137970:0x00137d18",
    }
    args, env = GUI.launcher_options(
        "Full replay", "Neutral", False, True, True, values,
        diagnostics=target,
    )
    assert "--full" in args
    assert env["PS2_WATCH_WORD"] == "0x0044081c"
    assert env["PS2_TRACE_STORE"] == "0x0044081c"
    assert env["PS2_TRACE_V0"] == "0x00137970:0x00137d18"
    assert not any("TRACE" in key or "WATCH" in key
                   for key in GUI.launcher_options(
                       "Recover translation cache", "Neutral", False,
                       False, False, values, diagnostics=target)[1])
    for invalid in ("5", "0x0044081d", "-1", "0x100000000", "unknown"):
        try:
            GUI.diagnostic_overrides({"Trace guest stores": invalid})
        except ValueError:
            pass
        else:
            raise AssertionError(f"accepted invalid store watch: {invalid}")
    for invalid in ("0x1:0x2", "0x4000:0x3000", "0x1000:0x4000", "abc"):
        try:
            GUI.diagnostic_overrides({"Trace V0 writes": invalid})
        except ValueError:
            pass
        else:
            raise AssertionError(f"accepted invalid V0 range: {invalid}")


def test_game_tab_command_and_environment():
    with tempfile.TemporaryDirectory() as temporary:
        disc = Path(temporary)
        (disc / "SYSTEM.CNF").write_text(
            r"BOOT2 = cdrom0:\\SLUS_214.42;1" + "\n", encoding="ascii"
        )
        (disc / "SLUS_214.42").write_bytes(b"synthetic ELF fixture")
        vars = {
            "disc": c_fake_variable(str(disc)),
            "mode": c_fake_variable("Full replay"),
            "pad": c_fake_variable("Neutral"),
            "accept_ir": c_fake_variable(False),
            "window": c_fake_variable(True),
            "snapshot": c_fake_variable(True),
            "speed": c_fake_variable("150%"),
            "cache_miss_resume": c_fake_variable(False),
            "precompile_all": c_fake_variable(True),
            "fast_overlays": c_fake_variable(True),
            "diagnostics": {
                label: c_fake_variable("")
                for label in GUI.DIAGNOSTIC_SETTINGS
            },
            "numeric": {label: c_fake_variable(value)
                        for label, value in gui_values(GUI.default_settings()).items()},
        }
        vars["fields"] = {key: c_fake_variable(default) for key, (_, default, _) in GUI.RUNTIME_SETTINGS.items()}
        vars["fields"]["display_aspect"] = c_fake_variable("4:3 (PS2)")
        vars["fields"]["deinterlace"] = c_fake_variable("Automatic")
        vars["fields"]["resolution_scale"] = c_fake_variable("1x")
        vars["fields"]["texture_upscale"] = c_fake_variable("Off")
        instance = SimpleNamespace(**vars)
        env = {"EXPANSION_PER_PASS": "99", "PS2_DISC_ROOT": "stale", "PS2_PAD0_SCRIPT": "1:1:cross", "PS2_TRACE_IPU": "1", "PS2_IOP_AOT_VERIFY": "1"}
        command = GUI.Launcher.game_command(instance, env)
        assert command[:4] == [
            "cmd.exe", "/d", "/c", r"scripts_r5900\run_ps2_game.bat"
        ], command
        assert "--full" in command and "--replay-after-expand" in command
        assert env["EXPANSION_PER_PASS"] == "128"
        assert env["PS2_DISC_ROOT"] == str(disc.resolve())
        assert env["PS2_SPEED_PERCENT"] == "150"
        assert env["EE_WEBGPU_ASPECT"] == "4:3"
        assert env["EE_WEBGPU_DEINTERLACE"] == "0"
        assert env["PS2_SCALE"] == "1"
        assert env["PS2_TEXTURE_UPSCALE"] == "0"
        instance.fields["texture_upscale"] = c_fake_variable("2x (Scale2x)")
        GUI.Launcher.game_command(instance, env)
        assert env["PS2_TEXTURE_UPSCALE"] == "2"
        for name, value in GUI.RESOLUTION_SCALES.items():
            instance.fields["resolution_scale"] = c_fake_variable(name)
            GUI.Launcher.game_command(instance, env)
            assert env["PS2_SCALE"] == value
        for name, value in GUI.DEINTERLACE_MODES.items():
            instance.fields["deinterlace"] = c_fake_variable(name)
            GUI.Launcher.game_command(instance, env)
            assert env["EE_WEBGPU_DEINTERLACE"] == value
        instance.fields["display_aspect"] = c_fake_variable("Native pixels")
        GUI.Launcher.game_command(instance, env)
        assert env["EE_WEBGPU_ASPECT"] == "native"
        assert env["PS2_IDLE_SKIP"] == "1"
        assert not any(key in env for key in ("PS2_PAD0_SCRIPT", "PS2_TRACE_IPU", "PS2_IOP_AOT_VERIFY"))
        assert env["PRECOMPILE_ALL"] == "1"
        assert "--live-full-relink" not in command
        assert GUI.default_settings()["speed"] == "100%"

        instance.cache_miss_resume = c_fake_variable(True)
        instance.fast_overlays = c_fake_variable(False)
        instance.precompile_all = c_fake_variable(False)
        command = GUI.Launcher.game_command(instance, env)
        assert "--replay-after-expand" not in command
        assert "--live-full-relink" in command
        assert env["PRECOMPILE_ALL"] == "0"
        instance.fast_overlays = c_fake_variable(True)
        command = GUI.Launcher.game_command(instance, env)
        assert "--live-full-relink" not in command
        instance.diagnostics["Trace guest stores"] = c_fake_variable("0x0044081c")
        command = GUI.Launcher.game_command(instance, env)
        assert "--live-full-relink" not in command
        assert env["PS2_TRACE_STORE"] == "0x0044081c"
        instance.diagnostics["Trace guest stores"] = c_fake_variable("")
        GUI.Launcher.game_command(instance, env)
        assert "PS2_TRACE_STORE" not in env


def test_runtime_options():
    defaults = GUI.default_settings()
    assert defaults["idle_skip"] is True
    assert defaults["pad_script"] == "200:8:cross"
    assert defaults["trace_iop_sema"] == "128"
    assert defaults["trace_rpc_args"] == "0x80000593"
    for key in GUI.RUNTIME_GATED_FIELDS:
        assert defaults[key] and defaults[f"{key}_enabled"] is False
    assert GUI.runtime_overrides("Full replay", "Neutral", True, True, {}) == {"PS2_IDLE_SKIP": "1"}
    assert GUI.runtime_overrides("Full replay", "Scripted", True, True, {})["PS2_PAD0_SCRIPT"] == "200:8:cross"
    with tempfile.TemporaryDirectory() as temporary:
        path = Path(temporary)
        settings_path = path / "settings.json"
        settings_path.write_text(json.dumps({"pad": "Neutral", "iop_aot": str(path), "iop_capture": "", "pad_script": ""}), encoding="utf-8")
        restored, warning = GUI.load_settings(settings_path)
        assert not warning and restored["idle_skip"] is True
        assert restored["iop_aot_enabled"] is True and restored["iop_aot"] == str(path)
        assert restored["iop_capture_enabled"] is False and restored["iop_capture"] == defaults["iop_capture"]
        assert restored["pad_script"] == defaults["pad_script"]
        for key in GUI.RUNTIME_GATED_FIELDS:
            restored[f"{key}_enabled"] = True
        restored["pad"] = "Scripted"
        restored["pad_script"] = "740:8:cross;3500:4:start+circle"
        restored["idle_skip"] = False
        library = path / ("test.dll" if sys.platform == "win32" else "test.so")
        library.touch()
        restored["iop_aot"] = str(path)
        restored["iop_capture"] = str(path / "capture")
        restored["iop_verify"] = True
        restored["trace_ipu"] = True
        restored["trace_cdvd"] = True
        restored["trace_rpc_args"] = "0x80000592"
        restored["trace_iop_sema"] = "0"
        restored["frame_dir"] = str(path / "frames")
        restored["frame_interval"] = "30"
        restored["dump_ram"] = str(path / "ram.bin")
        GUI.save_settings(settings_path, restored)
        again, warning = GUI.load_settings(settings_path)
        assert not warning and again["pad_script"] == restored["pad_script"]
        assert again["idle_skip"] is False and again["iop_verify"] is True
        values = {key: again[key] for key in GUI.RUNTIME_SETTINGS}
        args, env = GUI.launcher_options(
            "Full replay", "Scripted", False, True, True, gui_values(again), runtime=values)
        assert "--neutral" not in args and "--cross" not in args
        assert env["PS2_PAD0_SCRIPT"] == "740:8:cross,3500:4:start+circle"
        assert env["PS2_IDLE_SKIP"] == "0"
        assert env["PS2_IOP_AOT"] == str(path.resolve())
        assert env["PS2_IOP_AOT_CAPTURE"] == str(path.resolve() / "capture")
        assert env["PS2_IOP_AOT_VERIFY"] == "1"
        assert env["PS2_TRACE_IPU"] == env["PS2_TRACE_CDVD"] == "1"
        assert env["PS2_TRACE_RPC_ARGS"] == str(0x80000592)
        assert env["PS2_TRACE_IOP_SEMA"] == "0"
        assert env["PS2_FRAME_DUMP"] == f"{path.resolve() / 'frames'}:30"
        assert env["PS2_DUMP_RAM"] == str(path.resolve() / "ram.bin")
        assert not (path / "frames").exists() and not (path / "capture").exists()
        GUI.prepare_runtime_outputs(env)
        assert (path / "frames").is_dir() and (path / "capture").is_dir()
        again["iop_aot_enabled"] = False
        GUI.save_settings(settings_path, again)
        disabled, warning = GUI.load_settings(settings_path)
        assert not warning and not disabled["iop_aot_enabled"] and disabled["iop_aot"] == str(path)
        matched = GUI.runtime_overrides("Matched neutral/Cross", "Scripted", True, True, values)
        assert not any(key in matched for key in ("PS2_PAD0_SCRIPT", "PS2_IOP_AOT_CAPTURE", "PS2_FRAME_DUMP", "PS2_DUMP_RAM"))
        assert GUI.runtime_overrides("Recover translation cache", "Scripted", True, True, values) == {}
        neutral = GUI.runtime_overrides("Full replay", "Neutral", False, False, values)
        assert "PS2_PAD0_SCRIPT" not in neutral and "PS2_FRAME_DUMP" not in neutral

        # A clean installation has no module directory yet. Both enabled
        # controls must launch capture, not reject the missing library.
        modules = path / "iop-aot" / "modules"
        bootstrap = {
            "iop_aot_enabled": True, "iop_aot": str(modules),
            "iop_capture_enabled": True, "iop_capture": str(path / "capture"),
        }
        first = GUI.runtime_overrides("Full replay", "Neutral", True, True, bootstrap)
        assert first["PS2_IOP_AOT_BUILD_OUT"] == str(modules.parent.resolve())
        assert "PS2_IOP_AOT" not in first
        assert "PS2_IOP_AOT_CAPTURE" in first
        modules.mkdir(parents=True)
        empty = GUI.runtime_overrides("Full replay", "Neutral", True, True, bootstrap)
        assert empty == first
        (modules / library.name).touch()
        second = GUI.runtime_overrides("Full replay", "Neutral", True, True, bootstrap)
        assert second["PS2_IOP_AOT"] == str(modules.resolve())
        assert "PS2_IOP_AOT_BUILD_OUT" not in second
        try:
            GUI.runtime_overrides("Full replay", "Neutral", True, True,
                                  {**bootstrap, "iop_capture_enabled": False,
                                   "iop_aot": str(path / "missing.dll")})
        except ValueError:
            pass
        else:
            raise AssertionError("accepted a missing load-only library")
    for raw in ("", "0:1:cross", "1:601:cross", "1:1:bad", "1:1:cross+", "1234567890:1:cross"):
        try:
            GUI.validate_pad_script(raw)
        except ValueError:
            pass
        else:
            raise AssertionError(f"accepted invalid pad script: {raw}")
    try:
        GUI.runtime_overrides("Full replay", "Neutral", True, True, {"iop_verify": True})
    except ValueError:
        pass
    else:
        raise AssertionError("accepted AOT verification without a library")


def test_live_deinterlacing():
    from unittest.mock import Mock
    with tempfile.TemporaryDirectory() as temporary:
        path = Path(temporary) / "session.mode"
        other = Path(temporary) / "other.mode"
        other.write_bytes(b"7")
        variable = c_fake_variable("Automatic")
        session = SimpleNamespace(deinterlace_file=path, fields={"deinterlace": variable},
                                  status=Mock())
        for name, value in GUI.DEINTERLACE_MODES.items():
            variable.m_value = name
            GUI.Launcher.change_deinterlace(session)
            assert path.read_bytes() == value.encode("ascii")
            assert other.read_bytes() == b"7"
        variable.m_value = "Off"
        GUI.Launcher.change_deinterlace(session)
        assert path.read_bytes() == b"1"
        GUI.Launcher.clear_deinterlace_file(session)
        assert session.deinterlace_file is None and not path.exists()
        GUI.Launcher.change_deinterlace(session)
        assert not path.exists() and other.exists()


def test_live_display_aspect():
    from unittest.mock import Mock
    with tempfile.TemporaryDirectory() as temporary:
        path = Path(temporary) / "session.aspect"
        other = Path(temporary) / "session.mode"
        other.write_bytes(b"7")
        variable = c_fake_variable("4:3 (PS2)")
        session = SimpleNamespace(aspect_file=path, fields={"display_aspect": variable},
                                  status=Mock())
        for name, value in GUI.DISPLAY_ASPECTS.items():
            variable.m_value = name
            GUI.Launcher.change_display_aspect(session)
            assert path.read_bytes() == value.encode("ascii")
            assert other.read_bytes() == b"7"
        GUI.Launcher.clear_aspect_file(session)
        assert session.aspect_file is None and not path.exists()
        GUI.Launcher.change_display_aspect(session)
        assert not path.exists() and other.exists()


def test_game_context_menu():
    from unittest.mock import Mock, patch

    fields = {key: Mock() for key in ("display_aspect", "deinterlace")}
    instance = SimpleNamespace(fields=fields, toggle_fullscreen=Mock(), close_session=Mock())
    main, aspect, interlace = Mock(), Mock(), Mock()
    with patch.object(GUI.tk, "Menu", side_effect=[main, aspect, interlace], create=True):
        GUI.Launcher.create_game_context_menu(instance)
    assert instance.game_context_menu is main
    for submenu, key, options in (
        (aspect, "display_aspect", GUI.DISPLAY_ASPECTS),
        (interlace, "deinterlace", GUI.DEINTERLACE_MODES),
    ):
        assert submenu.add_radiobutton.call_count == len(options)
        for call, name in zip(submenu.add_radiobutton.call_args_list, options):
            assert call.kwargs == {"label": name, "value": name, "variable": fields[key]}

    # Only a complete click over the embedded viewport opens the menu.
    position = (400, 300)
    game_view = Mock()
    tabs = Mock()
    tabs.select.return_value = str(game_view)
    session = SimpleNamespace(
        tabs=tabs, game_view=game_view, embedded_running=True,
        context_pressed=False, context_armed=False, context_open=False,
        fullscreen_active=False, fullscreen_transition=None,
        read_context_input=Mock(side_effect=[
            (False, None), (True, None), (False, position),
            (True, position), (True, position), (False, position),
            (True, position), (False, None),
        ]),
        show_game_context_menu=Mock(), after=Mock(),
    )
    session.poll_game_context_input = lambda: GUI.Launcher.poll_game_context_input(session)
    for _ in range(8):
        session.poll_game_context_input()
    session.show_game_context_menu.assert_called_once_with(*position)
    assert session.after.call_count == 8

    session.game_context_menu = main
    session.game_host = Mock()
    session.fullscreen_active = True
    session.close_requested = False
    session.stop_process = None
    GUI.Launcher.show_game_context_menu(session, *position)
    main.entryconfigure.assert_any_call(3, label="Exit fullscreen")
    main.tk_popup.assert_called_once_with(*position)
    main.grab_release.assert_called_once_with()
    assert not session.context_open
    session.embedded_running = False
    GUI.Launcher.show_game_context_menu(session, *position)
    main.tk_popup.assert_called_once_with(*position)


def test_fullscreen_controls():
    from unittest.mock import Mock

    game_view = Mock()
    tabs = Mock()
    button = Mock()
    button.winfo_manager.return_value = ""
    instance = SimpleNamespace(
        tabs=tabs, game_view=game_view, fullscreen_button=button,
        embedded_running=False, fullscreen_active=False, fullscreen_pending=False,
        fullscreen_transition=None, compile_paused=False, set_fullscreen=Mock(), status=Mock(),
    )
    tabs.select.return_value = "setup"
    GUI.Launcher.update_fullscreen_button(instance)
    button.pack_forget.assert_called_once_with()
    GUI.Launcher.toggle_fullscreen(instance)
    instance.set_fullscreen.assert_not_called()

    tabs.select.return_value = str(game_view)
    GUI.Launcher.update_fullscreen_button(instance)
    button.pack.assert_called_once_with(side="left", padx=(8, 0))
    button.state.assert_called_with(["disabled"])
    instance.embedded_running = True
    GUI.Launcher.update_fullscreen_button(instance)
    button.state.assert_called_with(["!disabled"])
    GUI.Launcher.toggle_fullscreen(instance)
    instance.set_fullscreen.assert_called_with(True)
    instance.cancel_fullscreen = lambda: GUI.Launcher.cancel_fullscreen(instance)
    instance.fullscreen_active = True
    GUI.Launcher.toggle_fullscreen(instance)
    instance.set_fullscreen.assert_called_with(False)
    instance.fullscreen_active = False
    instance.compile_paused = True
    instance.set_fullscreen.reset_mock()
    GUI.Launcher.toggle_fullscreen(instance)
    assert instance.fullscreen_pending
    instance.set_fullscreen.assert_not_called()
    GUI.Launcher.toggle_fullscreen(instance)
    assert not instance.fullscreen_pending
    instance.set_fullscreen.assert_called_once_with(False)
    instance.compile_paused = False

    # Held F11 must not repeatedly toggle fullscreen.
    hotkey = SimpleNamespace(
        read_fullscreen_key=Mock(side_effect=[False, True, True, False, True]),
        fullscreen_key_down=False, toggle_fullscreen=Mock(), after=Mock(),
        fullscreen_active=False, fullscreen_pending=False, escape_key_down=False,
        fullscreen_transition=None, poll_fullscreen_transition=Mock(),
    )
    hotkey.poll_fullscreen_hotkey = lambda: GUI.Launcher.poll_fullscreen_hotkey(hotkey)
    for _ in range(5):
        hotkey.poll_fullscreen_hotkey()
    assert hotkey.toggle_fullscreen.call_count == 2
    assert hotkey.after.call_count == 5

    # Native acknowledgement, not Tk geometry, commits fullscreen state.
    instance.fullscreen_active = False
    instance.fullscreen_window = Mock()
    instance.update_fullscreen_button = Mock()
    instance.game_host = Mock()
    GUI.Launcher.set_fullscreen(instance, True)
    assert not instance.fullscreen_active and instance.fullscreen_transition is True
    instance.fullscreen_window.request.assert_called_with(True)
    instance.fullscreen_window.poll.return_value = None
    GUI.Launcher.poll_fullscreen_transition(instance)
    assert instance.fullscreen_transition is True
    instance.fullscreen_window.poll.return_value = (True, True)
    GUI.Launcher.poll_fullscreen_transition(instance)
    assert instance.fullscreen_active and instance.fullscreen_transition is None
    GUI.Launcher.set_fullscreen(instance, False)
    instance.fullscreen_window.request.assert_called_with(False)
    instance.fullscreen_window.poll.return_value = (False, True)
    GUI.Launcher.poll_fullscreen_transition(instance)
    assert not instance.fullscreen_active and instance.fullscreen_transition is None
    assert not instance.game_host.mock_calls

    instance.fullscreen_window.request.side_effect = OSError("native failure")
    GUI.Launcher.set_fullscreen(instance, True)
    assert not instance.fullscreen_active and instance.fullscreen_transition is None
    instance.status.set.assert_called_with("Fullscreen transition failed: native failure")


def test_launch_close_button():
    from unittest.mock import Mock, patch

    launch = Mock()
    close_session = Mock()
    instance = SimpleNamespace(process=None, launch=launch, close_session=close_session)
    GUI.Launcher.toggle_launch(instance)
    launch.assert_called_once_with()
    close_session.assert_not_called()
    instance.process = Mock()
    GUI.Launcher.toggle_launch(instance)
    close_session.assert_called_once_with()

    process = Mock()
    process.pid = 1234
    process.poll.return_value = None
    killer = Mock()
    with patch.object(GUI.subprocess, "Popen", return_value=killer) as popen, \
            patch.object(GUI.subprocess, "CREATE_NO_WINDOW", 0x08000000, create=True):
        assert GUI.stop_process_tree(process) is killer
        assert popen.call_args.args[0] == ["taskkill.exe", "/PID", "1234", "/T", "/F"]
    process.poll.return_value = 0
    assert GUI.stop_process_tree(process) is None
    process.poll.return_value = None

    session = SimpleNamespace(
        process=process, stop_process=None, close_requested=False,
        embedded_running=True, game_host=Mock(), play=Mock(), status=Mock(),
        fullscreen_active=False, fullscreen_transition=None, force_close_timer=None, force_close_press=False,
        after=Mock(return_value="hold-timer"), after_cancel=Mock(),
    )
    session.play.instate.return_value = False
    for name in ("begin_force_close_hold", "cancel_force_close_hold",
                 "end_force_close_hold", "finish_force_close_hold"):
        setattr(session, name, getattr(GUI.Launcher, name).__get__(session))
    session.game_host.winfo_id.return_value = 99
    with patch.object(GUI, "request_embedded_close", return_value=True) as graceful, \
            patch.object(GUI, "stop_process_tree", return_value=killer) as force:
        GUI.Launcher.close_session(session)
        graceful.assert_called_once_with(99)
        force.assert_not_called()
        assert session.close_requested and session.stop_process is None
        session.play.configure.assert_called_with(text="Hold to force close")
        GUI.Launcher.close_session(session)
        force.assert_not_called()  # Ordinary click/menu activation is safe.
        assert session.begin_force_close_hold() == "break"
        assert session.after.call_args.args[0] == 2000
        assert session.end_force_close_hold() == "break"
        session.after_cancel.assert_called_with("hold-timer")
        force.assert_not_called()
        assert session.begin_force_close_hold() == "break"
        session.cancel_force_close_hold()  # Pointer leaves the button.
        assert session.end_force_close_hold() == "break"
        force.assert_not_called()
        assert session.begin_force_close_hold() == "break"
        session.after.call_args.args[1]()  # Full hold elapsed.
        force.assert_called_once_with(process)
        assert session.stop_process is killer
        session.play.configure.assert_called_with(text="Closing…")
        assert session.end_force_close_hold() == "break"
        GUI.Launcher.close_session(session)
        force.assert_called_once_with(process)

    session.stop_process = None
    session.close_requested = False
    session.embedded_running = False
    with patch.object(GUI, "stop_process_tree", return_value=killer) as force:
        GUI.Launcher.close_session(session)
        force.assert_not_called()
        assert session.close_requested
        assert session.begin_force_close_hold() == "break"
        callback = session.after.call_args.args[1]
        # A graceful exit during the hold must not kill the next session.
        session.cancel_force_close_hold()
        session.process = Mock()
        callback()
        force.assert_not_called()
        assert session.end_force_close_hold() == "break"
        session.process = process
        assert session.begin_force_close_hold() == "break"
        session.after.call_args.args[1]()
        force.assert_called_once_with(process)
        assert session.stop_process is killer


def test_game_window_environment():
    env = {"PS2_GS_PARENT_HWND": "123", "UNRELATED": "retained"}
    GUI.configure_game_window_environment(env, 987654)
    assert env == {
        "PS2_GS_PARENT_HWND": "987654", "UNRELATED": "retained"
    }
    GUI.configure_game_window_environment(env)
    assert env == {"UNRELATED": "retained"}
    for invalid in (0, -5, True, "bogus"):
        try:
            GUI.configure_game_window_environment(env, invalid)
        except ValueError:
            pass
        else:
            raise AssertionError(f"accepted invalid parent HWND {invalid!r}")


def test_direct_commands():
    direct = GUI.batch_tool_defaults("/nonexistent/PS2_GAME")
    for tool, defaults in direct.items():
        for flag in ("--trace-instructions", "--trace-instructions-window", "--trace-entry",
                     "--watch-word", "--trace-v0", "--trace-store"):
            assert defaults[flag] == "", (tool, flag)
    assert direct["Game runner (Python)"]["--trace"] is True
    assert "--trace" not in direct["Boot session"]
    assert direct["Boot session"]["--replay-after-expand"] is False
    assert direct["Game runner (Python)"]["--replay-after-expand"] is False
    assert direct["Boot session"]["--live-full-relink"] is False
    assert direct["Game runner (Python)"]["--live-full-relink"] is False
    assert direct["Boot session"]["--functions"] == "all"
    assert direct["Game runner (Python)"]["--functions"] == "all"
    assert 1 <= int(direct["Boot session"]["--emit-jobs"]) <= 32
    assert direct["Game runner (Python)"]["--auto-expand"] == "128"
    for tool in ("Boot session", "Game runner (Python)"):
        choices = [opt for options in TOOL_OPTIONS[tool].values()
                   for opt in options]
        names = [opt.name for opt in choices]
        assert names.count("--replay-after-expand") == 1
        assert names.count("--live-full-relink") == 1
        values = {**direct[tool], "--replay-after-expand": True}
        # The required source ELF is supplied by the UI's user-selected
        # disc file. We only test token generation, not loading the game.
        values["elf"] = "/tmp/dummy.elf"
        args = tool_arguments(tool, values, "")
        assert args.count("--replay-after-expand") == 1
        values["--replay-after-expand"] = False
        assert "--replay-after-expand" not in tool_arguments(tool, values, "")
        values["--live-full-relink"] = True
        assert tool_arguments(tool, values, "").count("--live-full-relink") == 1
        values["--live-full-relink"] = False
        assert "--live-full-relink" not in tool_arguments(tool, values, "")


def test_patched_game_command():
    from unittest.mock import Mock
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp).resolve()
        catalogue = SimpleNamespace(key="exact-elf:exact-pnach")
        instance = SimpleNamespace(
            mode=c_fake_variable("Full replay"), window=c_fake_variable(True),
            selected_patch_preview=Mock(return_value={"groups": ["Code group", "RAM group"], "aspect": "21:9"}),
            inspect_current_patches=Mock(return_value=catalogue), patch_catalogue=catalogue,
            patch_selections={}, disc=c_fake_variable(str(root / "disc")),
            fields={"patch_directory": c_fake_variable(str(root / "patches")),
                    "display_aspect": c_fake_variable("4:3 (PS2)")},
            patch_launch_mode=c_fake_variable("Authenticated"),
            patch_prepare_missing=c_fake_variable(True),
            executable=c_fake_variable(str(root / "runner.exe")),
            card=c_fake_variable(str(root / "card.ps2")),
        )
        command = GUI.Launcher.patched_game_command(instance)
        assert command[0] == sys.executable
        assert Path(command[1]).name == "launch_ps2_gui_patch.py"
        assert "--prepare-missing" in command and "--group=Code group" in command
        assert "--group=RAM group" in command
        assert instance.patch_selections[catalogue.key] == ["Code group", "RAM group"]
        assert instance.fields["display_aspect"].get() == "21:9"
        assert command[command.index("--mode") + 1] == "authenticated"
        instance.patch_launch_mode = c_fake_variable("Optimized (retained)")
        command = GUI.Launcher.patched_game_command(instance)
        assert "--prepare-missing" not in command
        assert command[command.index("--mode") + 1] == "optimized"
        instance.patch_launch_mode = c_fake_variable("Hybrid JIT")
        instance.hybrid_bridge = c_fake_variable(str(root / "bridge.dll"))
        instance.hybrid_discovery = c_fake_variable("8")
        instance.hybrid_toggle = c_fake_variable("")
        instance.hybrid_data_toggle = c_fake_variable("")
        instance.hybrid_idle = c_fake_variable(True)
        command = GUI.Launcher.patched_game_command(instance)
        assert command[command.index("--mode") + 1] == "hybrid-jit"
        assert "--bridge" in command and "--discover-misses" in command
        assert "--idle-skip" in command and "--prepare-missing" not in command
        instance.patch_launch_mode = c_fake_variable("Sparse AOT")
        instance.hybrid_discovery = c_fake_variable("0")
        instance.hybrid_toggle = c_fake_variable("600, 1200")
        command = GUI.Launcher.patched_game_command(instance)
        assert command[command.index("--mode") + 1] == "sparse-aot"
        assert "--bridge" not in command and command.count("--toggle-field") == 2
        instance.inspect_current_patches.return_value = SimpleNamespace(key="changed")
        try:
            GUI.Launcher.patched_game_command(instance)
        except ValueError as error:
            assert "refresh" in str(error)
        else:
            raise AssertionError("stale selection accepted")
    assert GUI.default_settings()["patch_launch_mode"] == "Unpatched"
    assert GUI.default_settings()["patch_prepare_missing"] is False


def test_all_settings_persistence():
    from unittest.mock import Mock, patch

    defaults = GUI.default_settings()
    settings = dict(defaults, patch_launch_mode="Hybrid JIT",
                    patch_prepare_missing=True, hybrid_bridge="custom/bridge.dll",
                    hybrid_discovery="128", hybrid_toggle="600, 1200",
                    hybrid_data_toggle="800", hybrid_idle=False,
                    resolution_scale="3x", texture_upscale="2x (Scale2x)", speed="150%",
                    patch_directory="custom/patches")
    key = "a" * 64 + ":" + "b" * 64
    settings["patch_preview_selections"] = {key: ["Widescreen", "Unlock"]}
    settings["numeric"] = {name: "123" for name in defaults["numeric"]}
    settings["diagnostics"] = {name: "0x1000" for name in GUI.DIAGNOSTIC_SETTINGS}
    settings["tool_options"] = {
        tool: {**{option.name: True if option.kind == "flag" else "custom"
                 for options in groups.values() for option in options}, "extra": "--extra"}
        for tool, groups in TOOL_OPTIONS.items()
    }
    fields = {name: c_fake_variable(value) for name, value in settings.items()
              if name not in ("numeric", "arguments", "tool_options", "diagnostics",
                              "patch_preview_selections")}
    instance = SimpleNamespace(
        fields=fields, patch_selections=settings["patch_preview_selections"],
        numeric={label: c_fake_variable(settings["numeric"][name])
                 for label, (name, _, _) in GUI.NUMERIC_SETTINGS.items()},
        diagnostics={label: c_fake_variable(value) for label, value in settings["diagnostics"].items()},
        tool_extra={tool: Mock() for tool in TOOL_OPTIONS},
        direct_values=lambda tool: {name: value for name, value in
                                    settings["tool_options"][tool].items() if name != "extra"},
        settings_save_timer="timer", after_cancel=Mock(),
    )
    for extra in instance.tool_extra.values():
        extra.get.return_value = "--extra"
    with tempfile.TemporaryDirectory() as temporary:
        path = Path(temporary) / "settings.json"
        with patch.object(GUI, "SETTINGS_PATH", path):
            GUI.Launcher.persist_settings(instance)
            restored, warning = GUI.load_settings(path)
            assert not warning
            assert restored == settings
            instance.after_cancel.assert_called_once_with("timer")
            assert instance.settings_save_timer is None

            # Missing legacy keys and invalid saved choices remain safe.
            GUI.save_settings(path, {"patch_launch_mode": "invalid"})
            restored, warning = GUI.load_settings(path)
            assert not warning and restored["patch_launch_mode"] == "Unpatched"
            assert restored["hybrid_discovery"] == "0"

    instance.after = Mock(return_value="next-timer")
    instance.autosave_settings = Mock()
    GUI.Launcher.queue_settings_save(instance)
    GUI.Launcher.queue_settings_save(instance)
    instance.after_cancel.assert_called_with("next-timer")
    instance.after.assert_called_with(350, instance.autosave_settings)

    # Checkbox changes save next-launch preferences, not live patch state.
    draft = SimpleNamespace(
        process=None, patch_catalogue=SimpleNamespace(key=key),
        patch_rows={"Widescreen": (c_fake_variable(True), None, None, True),
                    "Unlock": (c_fake_variable(False), None, None, True)},
        patch_selections={}, update_patch_preview=Mock(), queue_settings_save=Mock(),
    )
    GUI.Launcher.request_patch_group(draft, "Widescreen")
    assert draft.patch_selections == {key: ["Widescreen"]}
    draft.queue_settings_save.assert_called_once_with()


def test_hybrid_gui_options():
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        control = GUI.c_live_patch_control(root)
        assert not control.poll()
        (root / "ack-0.txt").write_bytes(b"1\n")
        assert control.poll() and control.active
        control.request(False)
        assert (root / "request-1.txt").read_bytes() == b"0\n"
        assert not control.poll() and control.active
        try:
            control.request(True)
        except ValueError:
            pass
        else:
            raise AssertionError("unacknowledged state change accepted")
        (root / "ack-1.txt").write_bytes(b"0\n")
        assert control.poll() and not control.active
        control.request(True)
        assert (root / "request-2.txt").read_bytes() == b"1\n"
        (root / "ack-2.txt").write_bytes(b"1\n")
        assert control.poll() and control.active
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        control = GUI.c_live_group_control(root, ["a", "b", "fixed"])
        (root / "groups.json").write_text(json.dumps({
            "schema": "ee-patch-groups-v1", "allowed": 3,
            "groups": [
                {"name": "a", "bit": 1, "kind": "executable", "reason": "Live toggle"},
                {"name": "b", "bit": 2, "kind": "ram", "reason": "Live pause/resume writes"},
                {"name": "fixed", "bit": 0, "kind": "executable", "reason": "Shared owner"},
            ]}), encoding="utf-8")
        assert not control.poll()
        (root / "ack-0.txt").write_bytes(b"3\n")
        assert control.poll() and control.active == 3
        control.request("a", False)
        assert (root / "request-1.txt").read_bytes() == b"2\n"
        assert control.pending and control.active == 3
        (root / "ack-1.txt").write_bytes(b"2\n")
        assert control.poll() and control.active == 2
        control.request("b", False)
        assert (root / "request-2.txt").read_bytes() == b"0\n"
        (root / "ack-2.txt").write_bytes(b"0\n")
        assert control.poll() and control.active == 0
        try:
            control.request("fixed", False)
        except ValueError:
            pass
        else:
            raise AssertionError("fixed group toggled")
        control.request("a", True)
        (root / "ack-3.txt").write_bytes(b"3\n")
        try:
            control.poll()
        except ValueError:
            pass
        else:
            raise AssertionError("mismatched acknowledgement accepted")
    assert GUI.parse_hybrid_fields("") == []
    assert GUI.parse_hybrid_fields("600, 1200") == [600, 1200]
    for invalid in ("1", "3,2", "2,2", "2,", "x", "4294967296"):
        try:
            GUI.parse_hybrid_fields(invalid)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid field schedule accepted")
    with tempfile.TemporaryDirectory() as temp:
        bridge = Path(temp) / "bridge.dll"
        bridge.touch()
        env = {}
        GUI.configure_unpatched_jit(env, bridge, "Full replay", True, True, True)
        assert env["PS2_EE_JIT_LIBRARY"] == str(bridge.resolve())
        assert env["PS2_EE_DIRECT_DISPATCH"] == "1"
        assert env["PS2_SKIP_HEADLESS_EXPANSION"] == "1"
        for mode, window, resume, overlays in (
            ("Automatic", True, True, True), ("Full replay", False, True, True),
            ("Full replay", True, False, True), ("Full replay", True, True, False),
        ):
            try:
                GUI.configure_unpatched_jit({}, bridge, mode, window, resume, overlays)
            except ValueError:
                pass
            else:
                raise AssertionError("incompatible unpatched JIT mode accepted")


def test_patch_catalogue_appearance_and_wheel():
    from unittest.mock import Mock

    assert GUI.patch_stripe_colour((65535,) * 3, (0,) * 3) == "#ededed"
    assert GUI.patch_stripe_colour((0,) * 3, (65535,) * 3) == "#121212"
    canvas, widget = Mock(), Mock()
    canvas.xview.return_value = canvas.yview.return_value = (0.25, 0.75)
    GUI.bind_patch_wheel(widget, canvas)
    callbacks = {call.args[0]: call.args[1] for call in widget.bind.call_args_list}
    assert set(callbacks) == {"<MouseWheel>", "<Button-4>", "<Button-5>"}
    for sequence, num, delta, state, steps, horizontal in (
        ("<MouseWheel>", 0, 120, 0, -3, False),
        ("<MouseWheel>", 0, -240, 0, 6, False),
        ("<MouseWheel>", 0, 30, 0, -3, False),
        ("<Button-4>", 4, 0, 0, -3, False),
        ("<Button-5>", 5, 0, 0, 3, False),
        ("<MouseWheel>", 0, -120, 1, 3, True),
    ):
        canvas.reset_mock()
        event = SimpleNamespace(num=num, delta=delta, state=state)
        assert callbacks[sequence](event) == "break"
        expected = canvas.xview_scroll if horizontal else canvas.yview_scroll
        other = canvas.yview_scroll if horizontal else canvas.xview_scroll
        expected.assert_called_once_with(steps, "units")
        other.assert_not_called()

    for bounds, delta in (((0.0, 1.0), 120), ((0.0, 1.0), -120),
                          ((0.0, 0.5), 120), ((0.5, 1.0), -120)):
        canvas.reset_mock()
        canvas.yview.return_value = bounds
        assert GUI.scroll_patch_canvas(canvas, SimpleNamespace(num=0, delta=delta, state=0)) == "break"
        canvas.yview_scroll.assert_not_called()

    # Description width follows the viewport and can shrink again without
    # relying on the previous requested width of the wrapped table.
    fixed = sum(GUI.PATCH_COLUMN_MINS) - GUI.PATCH_COLUMN_MINS[5]
    assert GUI.patch_table_widths(1800, fixed) == (1800, 1800 - fixed - 8)
    assert GUI.patch_table_widths(400, fixed) == (fixed + 240, 232)
    canvas.reset_mock()
    canvas.cget.side_effect = lambda key: {"borderwidth": 1, "highlightthickness": 0}[key]
    canvas.winfo_width.return_value = 1802
    canvas.winfo_height.return_value = 302
    canvas.itemcget.return_value = "1800"
    table = Mock()
    description = Mock()
    description.grid_info.return_value = {"column": 5, "row": 1, "padx": 4}
    description.cget.return_value = "232"
    group = Mock()
    group.grid_info.return_value = {"column": 0, "row": 1, "padx": 4}
    group.winfo_reqwidth.return_value = 300
    backing = Mock()
    backing.grid_info.return_value = {"column": 0, "columnspan": 7, "row": 1}
    table.grid_slaves.return_value = [description, group, backing]
    table.winfo_reqheight.return_value = 180
    fixed += 308 - GUI.PATCH_COLUMN_MINS[0]
    GUI.resize_patch_canvas(canvas, table, 1)
    description.configure.assert_called_once_with(wraplength=1800 - fixed - 8)
    canvas.configure.assert_called_once_with(scrollregion=(0, 0, 1800, 300))
    canvas.xview_moveto.assert_called_once_with(0.0)
    canvas.yview_moveto.assert_called_once_with(0.0)
    backing.winfo_reqwidth.assert_not_called()

    canvas.reset_mock()
    description.reset_mock()
    description.cget.return_value = str(1800 - fixed - 8)
    canvas.winfo_width.return_value = 802
    table.winfo_reqheight.return_value = 600
    GUI.resize_patch_canvas(canvas, table, 1)
    description.configure.assert_called_once_with(wraplength=232)
    canvas.itemconfigure.assert_called_once_with(1, width=fixed + 240)
    canvas.configure.assert_called_once_with(scrollregion=(0, 0, fixed + 240, 600))
    canvas.xview_moveto.assert_not_called()
    canvas.yview_moveto.assert_not_called()

    # No redundant geometry changes when the layout is already settled.
    canvas.reset_mock()
    description.reset_mock()
    description.cget.return_value = "232"
    canvas.itemcget.return_value = str(fixed + 240)
    GUI.resize_patch_canvas(canvas, table, 1)
    description.configure.assert_not_called()
    canvas.itemconfigure.assert_not_called()


def test_resolution_scale():
    assert GUI.default_settings()["resolution_scale"] == "1x"
    assert GUI.RESOLUTION_SCALES == {"1x": "1", "2x": "2", "3x": "3", "4x": "4"}
    with tempfile.TemporaryDirectory() as temporary:
        path = Path(temporary) / "settings.json"
        for value, expected in ((None, "1x"), ("3x", "3x"), ("invalid", "1x"),
                                ("5x", "1x"), (2, "1x")):
            saved = {"gui_scale": "150%"}
            if value is not None:
                saved["resolution_scale"] = value
            GUI.save_settings(path, saved)
            settings, warning = GUI.load_settings(path)
            assert not warning and settings["resolution_scale"] == expected
            assert "gui_scale" not in settings


def test_batch_route():
    batch = (ROOT / "scripts_r5900" / "run_ps2_game.bat").read_text(encoding="utf-8")
    assert '--max-expansion-dispatches=%MAX_EXPANSION_DISPATCHES%' in batch
    assert '--max-replay-dispatches=%MAX_REPLAY_DISPATCHES%' in batch
    assert '--watch-word=%PS2_WATCH_WORD%' in batch
    assert '--trace-store=%PS2_TRACE_STORE%' in batch
    assert '--trace-v0=%PS2_TRACE_V0%' in batch
    assert '%GUEST_TRACE_ARGS%' in batch
    assert 'if defined PS2_PAD0_SCRIPT set "CAPTURE_PROFILE=pad-script"' in batch
    assert '--target iop_recomp' in batch
    assert 'if /I "%~1"=="--replay-after-expand" (' in batch
    assert 'set "CACHE_MISS_ARGS=--replay-after-expand"' in batch
    assert '%SESSION_ARGS% %CACHE_MISS_ARGS% %LIVE_RELINK_ARG%' in batch
    assert 'if /I "%~1"=="--live-full-relink" (' in batch
    assert 'set "LIVE_RELINK_ARG=--live-full-relink"' in batch
    assert 'if "%PRECOMPILE_ALL%"=="0" set "COLD_FUNCTIONS=entry"' in batch
    assert 'if not defined EMIT_JOBS set "EMIT_JOBS=%NUMBER_OF_PROCESSORS%"' in batch
    # Matched and recovery modes have no auto-expansion to resume.
    assert 'ERROR: --replay-after-expand has no meaning during cache recovery.' in batch
    assert 'ERROR: --replay-after-expand has no meaning during matched replays.' in batch
    assert 'ERROR: --live-full-relink has no meaning during cache recovery.' in batch
    assert 'ERROR: --live-full-relink has no meaning during matched replays.' in batch
    assert 'ERROR: --live-full-relink requires live cache-miss resume.' in batch
    # Boot-session argv is forwarded to the game translation driver,
    # which owns the implementation of --replay-after-expand.
    session = (ROOT / "tools_r5900" / "run_boot_session.py").read_text(
        encoding="utf-8"
    )
    assert 'f"--report={report}", *forwarded,' in session
    assert '*(["--replay-after-expand"] if args.replay_after_expand else []),' in session
    assert '*forwarded,' in session
    driver = (ROOT / "tools_r5900" / "run_game.py").read_text(encoding="utf-8")
    assert 'parser.add_argument("--live-full-relink", action="store_true"' in driver
    assert 'c23_live = args.llvm_to_c is not None' in driver
    assert 'use_overlays = not (args.live_full_relink or c23_live)' in driver


def main():
    test_defaults_and_compatibility()
    test_launcher_flags_and_bounds()
    test_game_tab_command_and_environment()
    test_runtime_options()
    test_live_deinterlacing()
    test_live_display_aspect()
    test_game_context_menu()
    test_fullscreen_controls()
    test_launch_close_button()
    test_game_window_environment()
    test_direct_commands()
    test_patched_game_command()
    test_all_settings_persistence()
    test_hybrid_gui_options()
    test_resolution_scale()
    test_patch_catalogue_appearance_and_wheel()
    test_batch_route()
    print("launcher live cache-miss controls: PASS")


if __name__ == "__main__":
    main()
