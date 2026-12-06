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


def main():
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
