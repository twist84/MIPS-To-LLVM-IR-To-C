"""Native Direct runner preview, literal argv, process ownership and environment."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    cli = Path(sys.argv[1]).resolve()
    runner = Path(sys.executable).resolve()
    with tempfile.TemporaryDirectory(prefix="direct-runner-") as folder:
        root = Path(folder).resolve()
        sessions = root / "sessions"
        sessions.mkdir()
        env = dict(os.environ, PS2_STALE="bad", EE_WEBGPU_STALE="bad", LLVM_PROFILE_FILE="bad")
        if sys.platform == "win32":
            env["ps2_lowercase_stale"] = "bad"

        def invoke(command, args, code=0):
            run = subprocess.run([str(cli), command, str(root), str(runner), *args],
                                 env=env, capture_output=True, encoding="utf-8", errors="replace",
                                 timeout=20)
            assert run.returncode == code, run
            return run

        def literal(args):
            return ["--direct-arg=" + arg for arg in args]

        argv = ["", "two words", 'quote"inside', "slash\\", "space slash\\", "雪"]
        preview = invoke("direct-runner-preview", literal(argv)).stdout.splitlines()
        assert preview[0] == "MIPS_DIRECT_ARGV_V1" and preview[-1] == "END"
        assert bytes.fromhex(preview[1]).decode("utf-8") == subprocess.list2cmdline([str(runner), *argv])
        preview = invoke("direct-runner-preview", ["--direct-help"]).stdout.splitlines()
        assert bytes.fromhex(preview[1]).decode("utf-8") == subprocess.list2cmdline([str(runner), "--help"])
        assert not list(sessions.iterdir())

        card = root / "card.raw"
        with card.open("wb") as stream:
            stream.truncate(8650752)
        aspect_file = root / "aspect.mode"
        aspect_file.write_text("16:9", encoding="ascii")
        script = ("import json,os,sys;print(json.dumps({'argv':sys.argv[1:],"
                  "'cwd':os.getcwd(),'env':{k:v for k,v in os.environ.items() "
                  "if k.upper().startswith(('PS2_','EE_WEBGPU_')) or k.upper()=='LLVM_PROFILE_FILE'}}));"
                  "print('stderr captured',file=sys.stderr);sys.exit(7)")
        args = ["-c", script, *argv, "--gs-webgpu-window"]
        run = invoke("direct-runner-launch", [str(sessions), *literal(args),
                     "--aspect", "16:9", "--scale", "2", "--texture-upscale", "2",
                     "--deinterlace", "5", "--aspect-file", str(aspect_file),
                     "--memcard", str(card), "--parent-hwnd", "123"], code=7)
        row = next(json.loads(line) for line in run.stdout.splitlines() if line.startswith("{"))
        assert row["argv"] == [*argv, "--gs-webgpu-window"]
        assert Path(row["cwd"]) == root
        assert row["env"] == {"EE_WEBGPU_ASPECT": "16:9", "PS2_SCALE": "2",
            "PS2_TEXTURE_UPSCALE": "2", "EE_WEBGPU_DEINTERLACE": "5",
            "PS2_LAUNCHER_LIVE_PROGRESS": "1", "PS2_NATIVE_LAUNCHER_PROGRESS": "1",
            "EE_WEBGPU_ASPECT_FILE": str(aspect_file), "PS2_MEMCARD": str(card),
            "PS2_GS_PARENT_HWND": "123"}, row
        assert "stderr captured" in run.stdout and "supervisor exited 7" in run.stdout
        assert (sessions / "direct-1" / "runner.log").is_file()
        invoke("direct-runner-launch", [str(sessions), *literal(["-c", "pass"])])
        assert (sessions / "direct-2" / "runner.log").is_file()

        for bad in [["--parent-hwnd", "1"], ["--scale", "5"],
                    ["--direct-help", "--parent-hwnd", "1"],
                    ["--memcard", str(aspect_file)], ["--aspect-file", str(root / "absent")],
                    ["--aspect", "4:3", "--aspect", "16:9"],
                    ["--direct-arg=bad\targ"], ["--unknown", "1"]]:
            run = invoke("direct-runner-launch", [str(sessions), *bad], code=1)
            assert "refused" in run.stderr.lower(), run
        assert len(list(sessions.iterdir())) == 2
    print("Native Direct runner fixtures passed")


if __name__ == "__main__":
    main()
