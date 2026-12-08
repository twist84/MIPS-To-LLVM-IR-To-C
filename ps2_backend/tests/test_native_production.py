"""Unified production host smoke: invalid reference scripts are hashed, never run."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests_r5900/tools"))
from test_ee_patch_vsync import make_elf


def check_launcher_sources():
    # Inspect production implementation and headers, not just the entry
    # point. A source split must neither hide a Python fallback nor make
    # the check depend on which translation unit owns a native command.
    directory = ROOT / "launcher"
    sources = {path: path.read_text(encoding="utf-8")
               for path in sorted(directory.rglob("*"))
               if path.is_file() and path.suffix in (".cpp", ".h")
               and not path.stem.endswith("_test")}
    assert directory / "main.cpp" in sources, "launcher entry point missing"
    for forbidden in ("m_python", "m_native_replay", "native_launcher_backend.py",
                      "C++23 replay: Off", "Python (legacy)"):
        for path, source in sources.items():
            assert forbidden not in source, f"{path.relative_to(ROOT)}: {forbidden}"
    implementations = [source for path, source in sources.items()
                       if path.suffix == ".cpp"]
    for required in ('"launcher-catalogue"', '"launcher-import-settings"',
                     '"direct-runner-launch"', '"direct-runner-preview"',
                     "direct_preparation_invocation", "native_replay_arguments"):
        assert any(required in source for source in implementations), required


def main():
    check_launcher_sources()
    if sys.argv[1:] == ["--source-only"]:
        print("Native launcher production source checks passed")
        return
    cli, build, compiler = (Path(value).absolute() for value in sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="native-production-") as temp:
        root = Path(temp).resolve()
        disc = root / "disc"
        disc.mkdir()
        make_elf(disc / "GAME.ELF", 1)
        (disc / "SYSTEM.CNF").write_text("BOOT2=cdrom0:/GAME.ELF;1\n", encoding="ascii")
        tools = root / "tools_r5900"
        tools.mkdir()
        # These files are required by existing provenance, but must never be
        # parsed, imported or executed on the native production path.
        for name in ("run_game.py", "verify_ir.py", "shared_ee_ir.py",
                     "link_native_objects.py", "native_alu_certificate.py"):
            (tools / name).write_text("NOT VALID PYTHON SOURCE !!!\n", encoding="ascii")
        settings = root / "settings.json"
        settings.write_text(json.dumps({"discard_card_writes": True,
            "runtime": {"session_mode": "Full replay", "window": "0", "snapshot": "0",
                        "numeric_max_replay_dispatches": "16",
                        "numeric_boot_timeout_seconds": "120"}}), encoding="utf-8")
        env = {key: value for key, value in os.environ.items()
               if not key.startswith(("PS2_", "EE_WEBGPU_"))}
        env["PYTHONHOME"] = str(root / "nonexistent-python-home")
        # The already-running test harness is Python, not the child backend.
        # A subprocess that tries to start Python will lack a valid stdlib.
        catalogue_cli = cli.with_name(cli.name.replace("_llvm_cli", "_cli"))
        runner = build / ("ee_game_runner.exe" if os.name == "nt" else "ee_game_runner")
        direct_root = root / "direct"
        direct_root.mkdir()
        preview = subprocess.run([str(x) for x in (catalogue_cli, "direct-runner-preview",
            root, runner, "--direct-help")], env=env, capture_output=True, text=True, timeout=30)
        assert preview.returncode == 0 and "MIPS_DIRECT_ARGV_V1" in preview.stdout, preview
        direct = subprocess.run([str(x) for x in (catalogue_cli, "direct-runner-launch",
            root, runner, direct_root, "--direct-help")], env=env, capture_output=True, text=True, timeout=30)
        assert direct.returncode == 0, direct.stdout + direct.stderr
        assert (direct_root / "direct-1/runner.log").is_file()
        previous = None
        for warm in (False, True):
            session = root / ("warm" if warm else "cold")
            command = [cli, "run-disc-config", root, disc, build, "Release",
                       ROOT / "r5900", tools, compiler, session, settings, "auto", 2, 0]
            result = subprocess.run([str(x) for x in command], env=env,
                                    capture_output=True, text=True, timeout=300)
            assert result.returncode == 0, result.stdout + result.stderr
            response = json.loads(result.stdout)
            preparation = response["preparation"]
            assert preparation["ir_hit"] == warm and preparation["generation_hit"] == warm, response
            assert response["session"]["report"] is not None and not response["session"]["timed_out"], response
            if warm:
                assert preparation["selection"] == previous
            previous = preparation["selection"]
        print("Unified native production cold/warm replay passed with invalid Python references")


if __name__ == "__main__":
    main()
