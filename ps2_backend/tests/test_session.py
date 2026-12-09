"""Read-only native session planning against the existing Python supervisor."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
import r5900_layout
import native_launcher_backend as reference


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0
    with tempfile.TemporaryDirectory(prefix="backend-session-") as temp:
        root = Path(temp).resolve()
        disc = root / "Disc é"
        disc.mkdir()
        elf = disc / "GAME.ELF"
        elf.write_bytes(b"fixture")
        (disc / "SYSTEM.CNF").write_text("BOOT2=cdrom0:/GAME.ELF;1", encoding="ascii")
        r5900_layout.GENERATED_DIR = root / "generated"
        r5900_layout.RUNTIME_DIR = root / "runtime"
        key = r5900_layout.game_identity(elf)[0]
        game = root / "generated" / key
        runtime = root / "runtime" / key
        lib = root / "native library.dll"
        lib.touch()
        modules = root / "existing modules"
        modules.mkdir()
        (modules / ("module.DLL" if os.name == "nt" else "module.so")).touch()
        empty = root / "empty modules"
        empty.mkdir()
        previous = Path.cwd()
        os.chdir(root)
        try:
            def compare(values, bridge=None, speed="100", hwnd=None, stricter=False):
                nonlocal count
                args = SimpleNamespace(runtime_option=values, bridge=bridge, parent_hwnd=hwnd, speed=speed)
                expected = {}
                if hwnd is not None:
                    expected["PS2_GS_PARENT_HWND"] = str(hwnd)
                # The reference normally creates output directories. Intercept
                # this one side effect, and compare exactly what it requests.
                outputs = []
                def capture(env):
                    for name in ("PS2_IOP_AOT_CAPTURE", "PS2_FRAME_DUMP", "PS2_DUMP_RAM"):
                        if name in env:
                            path = Path(env[name].rsplit(":", 1)[0] if name == "PS2_FRAME_DUMP" else env[name])
                            if name == "PS2_DUMP_RAM":
                                path = path.parent
                            if path not in outputs:
                                outputs.append(path)
                try:
                    with patch.object(reference, "prepare_runtime_outputs", side_effect=capture):
                        command = reference.unpatched_command(args, disc, elf, expected)
                except (OSError, ValueError):
                    command = None
                run = subprocess.run([str(cli), "session-plan", str(root), str(disc),
                                      str(bridge) if bridge is not None else "-", speed,
                                      str(hwnd) if hwnd is not None else "-", *values],
                                     capture_output=True, encoding="utf-8", errors="replace")
                if command is None or stricter:
                    assert run.returncode == 1 and not run.stdout, (values, run)
                else:
                    assert run.returncode == 0, (values, run)
                    result = json.loads(run.stdout)
                    assert result["arguments"] == command[4:], (values, result, command)
                    # Compare paths semantically; Windows case/drive spelling
                    # can differ while identifying the same filesystem entry.
                    for name in ("PS2_DISC_ROOT", "PS2_EE_JIT_LIBRARY", "PS2_IOP_AOT",
                                 "PS2_IOP_AOT_BUILD_OUT", "PS2_IOP_AOT_CAPTURE", "PS2_DUMP_RAM"):
                        if name in expected:
                            assert Path(result["environment"].pop(name)) == Path(expected.pop(name))
                    if "PS2_FRAME_DUMP" in expected:
                        got_path, got_interval = result["environment"].pop("PS2_FRAME_DUMP").rsplit(":", 1)
                        ref_path, ref_interval = expected.pop("PS2_FRAME_DUMP").rsplit(":", 1)
                        assert Path(got_path) == Path(ref_path) and got_interval == ref_interval
                    assert result["environment"] == expected, (values, result, expected)
                    assert [Path(path) for path in result["output_directories"]] == outputs
                count += 1

            compare([])
            compare(["session_mode=Automatic"], speed="0", hwnd=12345)
            compare(["runtime_iop_aot_enabled=1", "runtime_iop_aot=" + str(lib), "runtime_iop_verify=1"])
            compare(["runtime_iop_aot_enabled=1", "runtime_iop_aot=" + str(modules)])
            compare(["runtime_iop_aot_enabled=1", "runtime_iop_capture_enabled=1"])
            compare(["runtime_iop_aot_enabled=1", "runtime_iop_capture_enabled=1",
                     "runtime_iop_aot=" + str(root / "other" / "modules")])
            compare(["runtime_iop_aot_enabled=1", "runtime_iop_capture_enabled=1", "runtime_iop_verify=1"])
            compare(["runtime_iop_aot_enabled=1", "runtime_iop_aot=" + str(empty)])
            compare(["runtime_iop_aot_enabled=1", "runtime_iop_aot="])
            compare(["runtime_iop_verify=1"])
            compare(["runtime_iop_capture_enabled=1", "runtime_dump_ram_enabled=1", "runtime_frame_dir_enabled=1"])
            compare(["runtime_iop_capture_enabled=1", "runtime_iop_capture=custom dir",
                     "runtime_frame_dir_enabled=1", "runtime_frame_interval=4294967295",
                     "runtime_dump_ram_enabled=1", "runtime_dump_ram=custom dir/dump.bin"])
            compare(["runtime_frame_dir_enabled=1", "runtime_frame_interval=0"])
            compare(["runtime_frame_dir_enabled=1", "window=0", "snapshot=0", "runtime_frame_interval=0"])
            compare(["runtime_frame_dir_enabled=1", "session_mode=Quick probe", "runtime_frame_interval=0"])
            compare(["runtime_dump_ram_enabled=1", "runtime_dump_ram=" + str(modules)])
            compare(["runtime_iop_capture_enabled=1", "runtime_iop_capture=" + str(lib)])
            compare(["runtime_iop_capture_enabled=1", "runtime_iop_capture=" + str(lib / "sub")], stricter=True)
            compare(["session_mode=Matched neutral/Cross", "runtime_dump_ram_enabled=1", "runtime_dump_ram=",
                     "runtime_iop_capture_enabled=1", "runtime_iop_capture="])
            compare(["session_mode=Recover translation cache", "runtime_iop_verify=1", "runtime_frame_dir_enabled=1"])
            compare(["unpatched_orc=1"], bridge=lib)
            compare(["unpatched_orc=1"])
            compare(["unpatched_orc=1"], bridge=modules)
            compare(["unpatched_orc=1", "window=0"], bridge=lib)
            compare(["unpatched_orc=1", "cache_miss_resume=0"], bridge=lib)
            compare(["unpatched_orc=1", "fast_overlays=0"], bridge=lib)
            compare(["unpatched_orc=1", "session_mode=Automatic"], bridge=lib)
            compare(["window=0"], hwnd=1)
            compare(["session_mode=Quick probe"], hwnd=1)
            compare([], hwnd=0, stricter=True)
            compare([], speed="123", stricter=True)

            # Graphical Automatic resolves immediately to Full replay.
            # Headless Automatic preflights both paths, but does not infer
            # cache authentication from a read-only planning command.
            settings = root / "native-settings.json"
            dest = root / "native-session"
            def native_plan(mode, overrides=None, outer=None, ok=True):
                options = {"session_mode": mode, "numeric_max_replay_dispatches": "",
                           "numeric_boot_timeout_seconds": ""}
                options.update(overrides or {})
                settings.write_text(json.dumps({"runtime": options, **(outer or {})}), encoding="utf-8")
                run = subprocess.run([str(cli), "native-replay-plan", str(root), str(disc),
                                      str(dest), str(settings)], capture_output=True, encoding="utf-8")
                assert not dest.exists()
                if not ok:
                    assert run.returncode == 1 and not run.stdout, run
                    return None
                assert run.returncode == 0, run
                return json.loads(run.stdout)

            for graphics in ({"window": "1", "snapshot": "0"},
                             {"window": "0", "snapshot": "1"},
                             {"window": "1", "snapshot": "1"}):
                outer = {"parent_hwnd": 12345} if graphics["window"] == "1" else {}
                auto = native_plan("Automatic", graphics, outer)
                assert auto == native_plan("Full replay", graphics, outer)
                assert auto["max_dispatches"] == 6000000 and auto["timeout_ms"] == 600000
                assert ("--gs-webgpu-window" in auto["arguments"]) == (graphics["window"] == "1")
                assert any(x.startswith("--gs-webgpu-snapshot=") for x in auto["arguments"]) == (graphics["snapshot"] == "1")
            explicit = native_plan("Automatic", {"numeric_max_replay_dispatches": "17",
                                                 "numeric_boot_timeout_seconds": "3"})
            assert explicit["max_dispatches"] == 17 and explicit["timeout_ms"] == 3000
            pending = native_plan("Automatic", {"window": "0", "snapshot": "0",
                                                "numeric_max_expansion_dispatches": ""})
            assert pending["automatic_pending"] and not pending["quick_probe"]
            assert pending["max_dispatches"] == 6000000 and pending["timeout_ms"] == 600000
            assert "--trace" in pending["arguments"]
            pending["automatic_pending"] = False
            assert pending == native_plan("Full replay", {"window": "0", "snapshot": "0",
                                                          "numeric_max_expansion_dispatches": ""})
            native_plan("Automatic", {"window": "0", "snapshot": "0"},
                        {"parent_hwnd": 12345}, ok=False)
            native_plan("Automatic", {"unpatched_orc": "1"}, ok=False)
            native_plan("Automatic", outer={"patch": {}}, ok=False)
            native_plan("Automatic", {"precompile_all": "0"}, ok=False)
            native_plan("Automatic", {"cache_miss_resume": "0"}, ok=False)
            native_plan("Automatic", {"fast_overlays": "0"}, ok=False)
            quick = native_plan("Quick probe", {"numeric_max_expansion_dispatches": ""})
            assert quick["quick_probe"] and quick["probe_miss_limit"] == 128
            assert quick["probe_passes"] == 8
            assert quick["max_dispatches"] == 100000 and quick["timeout_ms"] == 120000
            assert "--trace" not in quick["arguments"]
            assert "--memcard-discard-writes" in quick["arguments"]
            assert not any(x.startswith("--gs-") for x in quick["arguments"])
            custom = native_plan("Quick probe", {"numeric_max_expansion_dispatches": "19",
                                                 "numeric_max_replay_dispatches": "71",
                                                 "numeric_expansion_per_pass": "5",
                                                 "numeric_expansion_passes": "2",
                                                 "numeric_boot_timeout_seconds": "3"})
            assert custom["max_dispatches"] == 19 and custom["timeout_ms"] == 3000
            assert custom["probe_miss_limit"] == 5 and custom["probe_passes"] == 2
            assert all(key.startswith(("PS2_", "EE_WEBGPU_")) for key in custom["environment"])
            # P40 owns its fixed limits and rendering flags; all settings
            # are typed rather than inherited from the caller's environment.
            p40 = native_plan("Full replay", {"window": "0", "snapshot": "0"},
                              {"p40": {}})
            assert p40["max_dispatches"] == 40000000 and p40["timeout_ms"] == 600000
            assert "--gs-webgpu-window" in p40["arguments"]
            assert "--speed-percent=0" in p40["arguments"]
            expected = {"PS2_SPEED_PERCENT": "0", "PS2_HOST_AUDIO": "0",
                        "PS2_RUNTIME_PROFILE": "0", "PS2_REPORT_HOTSPOTS": "0",
                        "PS2_REPORT_BOUNDARY_TIMING": "0", "PS2_VU1_NATIVE_OVERLAP_PROFILE": "0",
                        "PS2_TRACE_BUFFERED": "1", "PS2_REPORT_PROGRESS_EVERY": "8192",
                        "PS2_REPORT_SNAPSHOT_MS": "2000", "PS2_DISPATCH_TRACE_EVERY": "1024",
                        "PS2_WINDOW_PUMP_STRIDE": "64", "PS2_EE_DIRECT_DISPATCH": "1",
                        "PS2_VU1_ASYNC": "1", "PS2_GS_ASYNC": "1", "PS2_VU1_JOIN_AT_FIELD": "0",
                        "PS2_GS_GPU_VRAM": "1", "PS2_GIF_IMAGE_DIGEST": "0"}
            assert all(p40["environment"][key] == value for key, value in expected.items()), p40
            benchmark_keys = ("PS2_RTC_FIXED_UTC", "PS2_VU1_REQUIRE_NATIVE",
                "PS2_VU1_DETERMINISTIC_JOIN", "PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN",
                "PS2_VIF1_DETERMINISTIC_BATCH", "PS2_VIF1_BATCH_VU1_LAUNCHES",
                "PS2_VIF1_BATCH_VU1_LIMIT", "PS2_VIF1_BATCH_VU1_PROBE",
                "PS2_VU1_WORKER_PROFILE", "PS2_VIF1_JOIN_PROFILE")
            assert all(key not in p40["environment"] for key in benchmark_keys)
            assert "PS2_GS_PACKED_DIRECT" not in p40["environment"]
            packed = native_plan("Full replay", {"window": "0", "snapshot": "0"},
                                 {"p40": {"gs_packed_direct": True}})
            assert packed["arguments"] == p40["arguments"]
            assert packed["environment"] == dict(p40["environment"], PS2_GS_PACKED_DIRECT="1")
            disabled = native_plan("Full replay", {"window": "0", "snapshot": "0"},
                                   {"p40": {"gs_packed_direct": False}})
            assert disabled == p40
            packed_sync = native_plan("Full replay", outer={"p40": {
                "gs_packed_direct": True, "sync_gs": True}})["environment"]
            assert packed_sync["PS2_GS_PACKED_DIRECT"] == "1"
            assert packed_sync["PS2_GS_ASYNC"] == "0"
            for bad in ({"gs_packed_direct": "1"}, {"gs_packed_direct": 1},
                        {"gs_packed_direct": True, "headless": True}):
                native_plan("Full replay", outer={"p40": bad}, ok=False)
            observation = native_plan("Full replay", outer={"p40": {"observation_join": True}})["environment"]
            assert observation["PS2_VU1_JOIN_AT_FIELD"] == "1"
            assert observation["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"] == "1"
            assert observation["PS2_VU1_DETERMINISTIC_JOIN"] == "0"
            assert observation["PS2_VIF1_DETERMINISTIC_BATCH"] == "0"
            assert observation["PS2_VIF1_BATCH_VU1_LAUNCHES"] == "0"
            for limit in (8, 16, 32):
                batch = native_plan("Full replay", outer={"p40": {"observation_join": True,
                    "deterministic_batch_limit": limit, "fixed_rtc_utc": 1795671645,
                    "worker_profile": True, "join_profile": True}})["environment"]
                assert batch["PS2_RTC_FIXED_UTC"] == "1795671645"
                assert batch["PS2_VU1_JOIN_AT_FIELD"] == "1"
                assert batch["PS2_VIF1_DETERMINISTIC_BATCH"] == "1"
                assert batch["PS2_VIF1_BATCH_VU1_LAUNCHES"] == "1"
                assert batch["PS2_VIF1_BATCH_VU1_LIMIT"] == str(limit)
                assert batch["PS2_VIF1_BATCH_VU1_PROBE"] == "0"
                assert batch["PS2_VU1_WORKER_PROFILE"] == "1"
                assert batch["PS2_VIF1_JOIN_PROFILE"] == "1"
            for utc in (946684800, 4102444799 - 9 * 60 * 60):
                fixed = native_plan("Full replay", outer={"p40": {"fixed_rtc_utc": utc}})
                assert fixed["environment"]["PS2_RTC_FIXED_UTC"] == str(utc)
            for bad in ({"fixed_rtc_utc": 946684799}, {"fixed_rtc_utc": 4102444799},
                        {"fixed_rtc_utc": "1795671645"}, {"fixed_rtc_utc": -1},
                        {"fixed_rtc_utc": True}, {"fixed_rtc_utc": 1.5},
                        {"deterministic_batch_limit": 32},
                        {"observation_join": True, "deterministic_batch_limit": 7},
                        {"observation_join": True, "deterministic_batch_limit": 4294967328},
                        {"observation_join": True, "deterministic_batch_limit": "32"},
                        {"observation_join": True, "sync_vu1": True},
                        {"observation_join": "1"}, {"require_native_vu1": True},
                        {"require_native_vu1": True, "vu1_aot": "off"},
                        {"require_native_vu1": "1"}, {"worker_profile": "1"},
                        {"worker_profile": True, "sync_vu1": True},
                        {"join_profile": True, "sync_vu1": True}):
                native_plan("Full replay", outer={"p40": bad}, ok=False)
            assert Path(p40["environment"]["PS2_VU1_AOT_CAPTURE_MISSES"]) == game / "vu1/capture"
            assert [Path(x) for x in p40["output_directories"]] == [game / "vu1/capture"]
            listen = native_plan("Full replay", outer={"p40": {"listen": True, "max_dispatches": 19,
                "sync_vu1": True, "sync_gs": True, "runtime_profile": True, "hotspots": True,
                "boundary_timing": True, "overlap_profile": True, "host_audio": False}})
            assert listen["max_dispatches"] == 19 and "--speed-percent=100" in listen["arguments"]
            for key in ("PS2_VU1_ASYNC", "PS2_GS_ASYNC", "PS2_HOST_AUDIO"):
                assert listen["environment"][key] == "0"
            for key in ("PS2_RUNTIME_PROFILE", "PS2_REPORT_HOTSPOTS",
                        "PS2_REPORT_BOUNDARY_TIMING", "PS2_VU1_NATIVE_OVERLAP_PROFILE"):
                assert listen["environment"][key] == "1"
            assert native_plan("Full replay", outer={"p40": {"listen": True}})["environment"]["PS2_HOST_AUDIO"] == "1"
            for bad in ({"max_dispatches": 0}, {"max_dispatches": 4294967296},
                        {"listen": "1"}, {"vu1_aot": "invalid"}, {"unknown": True}):
                native_plan("Full replay", outer={"p40": bad}, ok=False)
            native_plan("Quick probe", outer={"p40": {}}, ok=False)
            native_plan("Full replay", {"unpatched_orc": "1"}, {"p40": {}}, ok=False)
            p40_bridge = root / "p40-bridge.dll"
            p40_bridge.write_bytes(b"test bridge")
            bridge_hash = hashlib.sha256(p40_bridge.read_bytes()).hexdigest()
            p40_orc = native_plan("Full replay", {"unpatched_orc": "1"},
                {"p40": {}, "orc_bridge": str(p40_bridge), "orc_bridge_sha256": bridge_hash})
            assert p40_orc["orc_bridge_sha256"] == bridge_hash
            assert p40_orc["environment"]["PS2_EE_DIRECT_DISPATCH"] == "1"
            headless = native_plan("Full replay", outer={"p40": {"headless": True}})
            assert not any(x.startswith("--gs-") for x in headless["arguments"])
            assert headless["environment"]["PS2_GS_ASYNC"] == "0"
            assert headless["environment"]["PS2_GS_GPU_VRAM"] == "0"
            assert headless["environment"]["PS2_VU1_ASYNC"] == "1"
            native_plan("Full replay", outer={"p40": {"headless": "1"}}, ok=False)
            native_plan("Full replay", {"unpatched_orc": "1"},
                {"p40": {}, "orc_bridge": str(p40_bridge), "orc_bridge_sha256": "0" * 64}, ok=False)
            manifest = game / "vu1/static/vu1-objects.cmake"
            manifest.parent.mkdir(parents=True)
            manifest.touch()
            native_plan("Full replay", outer={"p40": {}}, ok=False)
            off = native_plan("Full replay", outer={"p40": {"vu1_aot": "off"}})
            assert off["environment"]["PS2_VU1_STATIC_IDENTITY"] == "off"
            assert "PS2_VU1_AOT" not in off["environment"]
            ext = ".obj" if os.name == "nt" else ".o"
            table = manifest.parent / ("table" + ext)
            program = manifest.parent / ("program_0" + ext)
            table.write_bytes(b"table fixture")
            program.write_bytes(b"program fixture")
            digest = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
            receipt = manifest.parent / "vu1-static-receipt.json"
            receipt.write_text(json.dumps({"backend": "llvm", "table_backend": "llvm",
                "table_sha256": digest(table), "programs": [
                    {"object": program.name, "object_sha256": digest(program)}]}), encoding="utf-8")
            manifest.write_text("set(EE_VU1_AOT_OBJECTS\n" +
                "".join('    "${CMAKE_CURRENT_LIST_DIR}/' + path.name + '"\n'
                        for path in (table, program)) + ")\n", encoding="utf-8")
            expected_identity = hashlib.sha256(("ps2-vu1-static-v1\n" +
                "\n".join(digest(path) for path in (manifest, table, program)) + "\n").encode()).hexdigest()
            for mode in ("auto", "static"):
                static = native_plan("Full replay", outer={"p40": {"vu1_aot": mode}})
                assert static["environment"]["PS2_VU1_STATIC_IDENTITY"] == expected_identity
                assert static["environment"]["PS2_VU1_AOT"] == "static"
            required = native_plan("Full replay", outer={"p40": {"vu1_aot": "static",
                "require_native_vu1": True, "observation_join": True, "deterministic_batch_limit": 32}})
            assert required["environment"]["PS2_VU1_REQUIRE_NATIVE"] == "1"
            assert required["environment"]["PS2_VU1_STATIC_IDENTITY"] == expected_identity
            alternate = root / "alternate-static"
            manifest.parent.rename(alternate)
            for mode in ("auto", "static"):
                explicit = native_plan("Full replay", outer={"p40": {"vu1_aot": mode,
                    "vu1_static_manifest": str(alternate / manifest.name)}})
                assert explicit["environment"]["PS2_VU1_STATIC_IDENTITY"] == expected_identity
                assert Path(explicit["vu1_static_manifest"]) == alternate / manifest.name
            relative = native_plan("Full replay", outer={"p40": {
                "vu1_static_manifest": "alternate-static/vu1-objects.cmake"}})
            assert relative["environment"]["PS2_VU1_STATIC_IDENTITY"] == expected_identity
            for bad in ({"vu1_aot": "off", "vu1_static_manifest": str(alternate / manifest.name)},
                        {"vu1_static_manifest": "alternate-static/missing.cmake"},
                        {"vu1_static_manifest": "missing/vu1-objects.cmake"},
                        {"vu1_static_manifest": ""}):
                native_plan("Full replay", outer={"p40": bad}, ok=False)
            alternate.rename(manifest.parent)
            program.write_bytes(b"changed")
            native_plan("Full replay", outer={"p40": {}}, ok=False)
            program.unlink()
            table.unlink()
            receipt.unlink()
            manifest.unlink()
            manifest.parent.rmdir()
            manifest.parent.parent.rmdir()
            game.rmdir()

            bootstrap = native_plan("Full replay", {"runtime_iop_aot_enabled": "1",
                "runtime_iop_capture_enabled": "1", "runtime_iop_aot": str(root / "native-aot/modules"),
                "runtime_iop_capture": str(root / "native-capture")})
            assert Path(bootstrap["iop_build_out"]) == root / "native-aot"
            assert "PS2_IOP_AOT_BUILD_OUT" not in bootstrap["environment"]
            assert "PS2_IOP_AOT" not in bootstrap["environment"]
            assert Path(bootstrap["environment"]["PS2_IOP_AOT_CAPTURE"]) == root / "native-capture"
            assert not (root / "native-aot").exists() and not (root / "native-capture").exists()
            native_plan("Full replay", {"runtime_iop_aot_enabled": "1",
                "runtime_iop_capture_enabled": "1", "runtime_iop_aot": str(root / "unsafe/modules"),
                "runtime_iop_capture": str(root / "unsafe/capture")}, ok=False)
            native_plan("Quick probe", outer={"parent_hwnd": 12345}, ok=False)
            native_plan("Quick probe", outer={"patch": {}}, ok=False)
            native_plan("Quick probe", {"unpatched_orc": "1"}, ok=False)
            matched = native_plan("Matched neutral/Cross", {"pad_profile": "Neutral",
                                  "cache_miss_resume": "0", "precompile_all": "0",
                                  "fast_overlays": "0"})
            assert matched["matched"] and not matched["quick_probe"]
            assert matched["max_dispatches"] == 6000000 and matched["timeout_ms"] == 600000
            assert "--trace" not in matched["arguments"]
            assert "--memcard-discard-writes" in matched["arguments"]
            assert not any(x.startswith("--gs-") for x in matched["arguments"])
            cross = native_plan("Matched neutral/Cross", {"pad_profile": "Cross replay",
                                "numeric_sif_poll_limit": "5", "numeric_loop_yield_resumes": "2"})
            assert cross["environment"]["PS2_PAD0_CROSS_FIRST_POLL"] == "200"
            assert cross["environment"]["PS2_PAD0_CROSS_POLL_COUNT"] == "8"
            assert "--sif-poll-limit=2048" in cross["arguments"]
            assert "--loop-yield-resumes=16" in cross["arguments"]
            native_plan("Matched neutral/Cross", {"unpatched_orc": "1"}, ok=False)
            native_plan("Matched neutral/Cross", {"accept_ir": "1"}, ok=False)
            native_plan("Matched neutral/Cross", outer={"patch": {}}, ok=False)
            native_plan("Matched neutral/Cross", outer={"parent_hwnd": 12345}, ok=False)
            recovery = native_plan("Recover translation cache")
            assert recovery["recover"] and recovery["timeout_ms"] == 600000
            assert recovery["max_dispatches"] == 0
            assert not recovery["arguments"] and not recovery["environment"]
            assert not recovery["output_directories"]
            native_plan("Recover translation cache", {"accept_ir": "1"}, ok=False)
            native_plan("Recover translation cache", {"unpatched_orc": "1"}, ok=False)
            native_plan("Recover translation cache", outer={"patch": {}}, ok=False)
            native_plan("Recover translation cache", outer={"parent_hwnd": 12345}, ok=False)
            assert not game.exists() and not runtime.exists() and not (root / "custom dir").exists()
            game.mkdir(parents=True)
            marker = game / "elf-identity.json"
            marker.write_text("{}", encoding="ascii")
            compare([])
            assert marker.read_text(encoding="ascii") == "{}"
        finally:
            os.chdir(previous)
    print(f"native filesystem-aware session planning: {count} cases passed")


if __name__ == "__main__":
    main()
