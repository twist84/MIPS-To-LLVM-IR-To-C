"""Real native VU1 capture, lift, static objects, table ABI and execution."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    cli, lifter, fixture, compiler = map(lambda p: Path(p).absolute(), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="native-vu1-") as temp:
        root = Path(temp).resolve()
        capture = root / "capture"
        subprocess.run([str(fixture), "capture", str(capture)], check=True)
        before = {p.name: digest(p) for p in capture.glob("*.bin")}
        out = root / "static"
        command = [str(cli), "build-vu1-static", str(capture), str(lifter), str(compiler), str(out)]
        run = subprocess.run(command, check=True, capture_output=True, text=True)
        receipt = json.loads(run.stdout)
        assert receipt == json.loads((out / "vu1-static-receipt.json").read_text())
        assert len(receipt["programs"]) == 3 and len(receipt["interpreter_only"]) == 1
        assert {row["capture"] for row in receipt["programs"]} | set(receipt["interpreter_only"]) == set(before)
        assert all(row["capture_sha256"] == before[row["capture"]] for row in receipt["programs"])
        assert before == {p.name: digest(p) for p in capture.glob("*.bin")}
        ext = ".obj" if os.name == "nt" else ".o"
        objects = [out / ("table" + ext), *[out / row["object"] for row in receipt["programs"]]]
        assert digest(objects[0]) == receipt["table_sha256"]
        assert all(digest(obj) == row["object_sha256"] for obj, row in zip(objects[1:], receipt["programs"]))
        assert digest(out / "vu1-objects.cmake") == receipt["manifest_sha256"]
        # Export the static table through the existing shared table entry
        # to exercise runtime registration without another full runner build.
        wrapper = root / "wrapper.ll"
        export = "dllexport " if os.name == "nt" else ""
        wrapper.write_text("declare ptr @ee_vu1_aot_static_table_v1()\n"
                           f"define {export}ptr @ee_vu1_aot_table_v1() {{\n"
                           "  %table = call ptr @ee_vu1_aot_static_table_v1()\n"
                           "  ret ptr %table\n}\n", encoding="utf-8")
        libs = root / "libs"
        libs.mkdir()
        library = libs / ("vu1.dll" if os.name == "nt" else "vu1.so")
        flags = ["-Wl,/noentry"] if os.name == "nt" else ["-fPIC"]
        subprocess.run([str(compiler), "--no-default-config", "--driver-mode=gcc",
                        "-shared", "-fuse-ld=lld", "-Wno-override-module", *flags,
                        str(wrapper), *map(str, objects), "-o", str(library)], check=True)
        replay = subprocess.run([str(fixture), "run", str(libs)], check=True,
                                capture_output=True, text=True)
        assert "PASS" in replay.stdout
        previous = digest(out / "vu1-static-receipt.json")
        refused = subprocess.run(command, capture_output=True)
        assert refused.returncode != 0 and digest(out / "vu1-static-receipt.json") == previous
        corrupt = next(capture.glob("*.bin"))
        corrupt.write_bytes(b"\0" * 16384)
        bad = root / "bad"
        refused = subprocess.run([*command[:-1], str(bad)], capture_output=True)
        assert refused.returncode != 0 and not bad.exists()
    print("Native VU1 static preparation and runtime table differential passed")


if __name__ == "__main__":
    main()
