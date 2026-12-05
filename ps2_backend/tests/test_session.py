"""Read-only native session planning against the existing Python supervisor."""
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
