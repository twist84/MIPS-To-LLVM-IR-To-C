"""Native process ownership, literal argv, environment and shared lock."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
import shared_ee_ir


def main():
    cli = Path(sys.argv[1]).resolve()
    python = Path(sys.executable).resolve()
    with tempfile.TemporaryDirectory(prefix="native-process-") as temp:
        root = Path(temp).resolve()
        cwd = root / "working space"
        cwd.mkdir()
        work = root / "ee"
        ir = work / "ir"
        ir.mkdir(parents=True)
        metadata = ir / "ee_functions.json"
        metadata.write_text("{}")
        manifest = root / "process.json"
        env = dict(os.environ, PS2_STALE="bad", EE_WEBGPU_STALE="bad", LLVM_PROFILE_FILE="bad")
        if sys.platform == "win32":
            env["ps2_lowercase_stale"] = "bad"
        args = ["", "spaces here", 'quote"inside', "backslash\\", "雪"]
        script = ("import json,os,sys; print(json.dumps({'argv':sys.argv[1:],"
                  "'cwd':os.getcwd(),'runtime':{k:v for k,v in os.environ.items() "
                  "if k.upper().startswith(('PS2_','EE_WEBGPU_')) or k.upper()=='LLVM_PROFILE_FILE'}}));"
                  "print('stderr captured',file=sys.stderr);sys.exit(7)")
        def write(name, arguments, timeout=0, overrides=None, lock=True):
            log = root / (name + ".log")
            request = {"executable": str(python), "working_directory": str(cwd), "log": str(log),
                       "arguments": arguments, "environment": overrides or {}, "timeout_ms": timeout}
            if lock:
                request["shared_metadata"] = str(metadata)
            manifest.write_text(json.dumps(request), encoding="utf-8")
            return log
        def invoke(ok=True):
            result = subprocess.run([str(cli), "supervise", str(manifest)], env=env,
                                    capture_output=True, encoding="utf-8", errors="replace", timeout=20)
            assert result.returncode == (0 if ok else 1), result
            if ok:
                return json.loads(result.stdout)
            assert not result.stdout
        log = write("literal", ["-c", script, *args], overrides={"PS2_SPEED_PERCENT": "100"})
        receipt = invoke()
        assert receipt["exit_code"] == 7 and not receipt["timed_out"]
        lines = log.read_text(encoding="utf-8").splitlines()
        row = next(json.loads(line) for line in lines if line.startswith("{"))
        assert row["argv"] == args and Path(row["cwd"]) == cwd
        assert row["runtime"] == {"PS2_SPEED_PERCENT": "100"}
        assert "stderr captured" in lines
        invoke(False)
        blocked = write("locked", ["-c", "pass"])
        with shared_ee_ir.ir_lock(work):
            invoke(False)
        assert not blocked.exists()
        assert invoke()["exit_code"] == 0
        child_marker = cwd / "escaped"
        child = ("import time,pathlib;time.sleep(2);"
                 "pathlib.Path('escaped').write_text('unexpected')")
        parent = ("import subprocess,sys,time;subprocess.Popen([sys.executable,'-c',sys.argv[1]]);"
                  "print('ready',flush=True);time.sleep(30)")
        log = write("timeout", ["-c", parent, child], timeout=1000)
        receipt = invoke()
        assert receipt["timed_out"] and receipt["exit_code"] == 1
        assert "ready" in log.read_text()
        time.sleep(2.1)
        assert not child_marker.exists()
        with shared_ee_ir.ir_lock(work):
            pass
        # Verify incremental output before child exit, exact final drain,
        # and the same timeout/descendant cleanup with the relay enabled.
        log = write("relay", ["-c", "import sys,time;print('first',flush=True);"
            "time.sleep(1);print('last',flush=True);sys.exit(7)"])
        request = json.loads(manifest.read_text())
        request["relay_output"] = True
        manifest.write_text(json.dumps(request), encoding="utf-8")
        with subprocess.Popen([str(cli), "supervise", str(manifest)], env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as process:
            first = process.stdout.readline()
            assert first.rstrip(b"\r\n") == b"first" and process.poll() is None
            remaining, status = process.communicate(timeout=20)
            assert process.returncode == 0
        assert (first + remaining).replace(b"\r\n", b"\n") == log.read_bytes().replace(b"\r\n", b"\n")
        assert json.loads(status)["exit_code"] == 7
        log = write("relay-timeout", ["-c", parent, child], timeout=1000)
        request = json.loads(manifest.read_text())
        request["relay_output"] = True
        manifest.write_text(json.dumps(request), encoding="utf-8")
        result = subprocess.run([str(cli), "supervise", str(manifest)], env=env,
                                capture_output=True, timeout=20)
        assert result.returncode == 0 and json.loads(result.stderr)["timed_out"]
        assert b"ready" in result.stdout
        time.sleep(2.1)
        assert not child_marker.exists()
        with shared_ee_ir.ir_lock(work):
            pass
        invalid = write("invalid", ["-c", "pass"], overrides={"PATH": "bad"})
        invoke(False)
        assert not invalid.exists()
    print("native process supervision passed")


if __name__ == "__main__":
    main()
