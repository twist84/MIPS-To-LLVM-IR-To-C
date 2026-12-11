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


def link_static_table(root, compiler, objects):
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
    return libs


def main():
    cli, lifter, fixture, compiler = map(lambda p: Path(p).absolute(), sys.argv[1:])
    build = fixture.parent.parent
    source = Path(__file__).resolve().parents[2]
    runner = fixture.with_name("ee_game_runner.exe" if os.name == "nt" else "ee_game_runner")
    with tempfile.TemporaryDirectory(prefix="native-vu1-") as temp:
        root = Path(temp).resolve()
        capture = root / "capture"
        subprocess.run([str(fixture), "capture", str(capture)], check=True)
        before = {p.name: digest(p) for p in capture.glob("*.bin")}
        out = root / "static"
        command = [str(cli), "build-vu1-static", str(capture), str(lifter), str(compiler), str(out)]
        run = subprocess.run(command, capture_output=True, text=True)
        if run.returncode:
            for log in sorted(root.glob("static.native-vu1-stage-*/*.log")):
                print(f"{log.name}: {log.read_text(errors='replace')}", file=sys.stderr)
            raise AssertionError(run.stdout + run.stderr)
        receipt = json.loads(run.stdout)
        assert receipt == json.loads((out / "vu1-static-receipt.json").read_text())
        policy = subprocess.check_output([str(lifter), "--arithmetic-policy"], text=True).strip()
        abi = int(subprocess.check_output([str(lifter), "--vu1-aot-abi"], text=True))
        expected_policy = os.environ.get("BACKEND_EXPECTED_ARITHMETIC_POLICY")
        if expected_policy is not None:
            assert policy == expected_policy
        assert receipt["arithmetic_policy"] == policy
        assert receipt["vu1_aot_abi"] == abi
        assert {
            20: "strict-booth-v1",
            0x80000018: "full-significand-native-root-conversion-add-mac-v5",
            0x80000019: "native-direct-mul-v6",
            0x8000001A: "native-mixed-add-v7",
            0x8000001D: "native-estimate-x86-64-v8r1",
            0x8000001E: "native-efu-x86-64-v9r1",
        }[abi] == policy
        assert subprocess.check_output([str(runner), "--arithmetic-policy"], text=True).strip() == policy
        assert int(subprocess.check_output([str(runner), "--vu1-aot-abi"], text=True)) == abi
        assert len(receipt["programs"]) == 3 and len(receipt["interpreter_only"]) == 1
        assert {row["capture"] for row in receipt["programs"]} | set(receipt["interpreter_only"]) == set(before)
        assert all(row["capture_sha256"] == before[row["capture"]] for row in receipt["programs"])
        assert before == {p.name: digest(p) for p in capture.glob("*.bin")}
        ext = ".obj" if os.name == "nt" else ".o"
        objects = [out / ("table" + ext), *[out / row["object"] for row in receipt["programs"]]]
        assert digest(objects[0]) == receipt["table_sha256"]
        assert all(digest(obj) == row["object_sha256"] for obj, row in zip(objects[1:], receipt["programs"]))
        assert digest(out / "vu1-objects.cmake") == receipt["manifest_sha256"]
        libs = link_static_table(root, compiler, objects)
        replay = subprocess.run([str(fixture), "run", str(libs)],
                                capture_output=True, text=True)
        assert replay.returncode == 0 and "PASS" in replay.stdout, (
            f"shared VU1 replay policy={policy} ABI={abi:#010x} exit={replay.returncode} "
            f"(0x{replay.returncode & 0xffffffff:08x})\n"
            + replay.stdout + replay.stderr)
        identity = hashlib.sha256(("ps2-vu1-static-v1\n" +
            "\n".join(digest(p) for p in [out / "vu1-objects.cmake", *objects]) + "\n").encode()).hexdigest()
        env = dict(os.environ, PS2_VU1_STATIC_IDENTITY=identity)
        rejected = subprocess.run([str(runner), "--help"], env=env, capture_output=True, text=True)
        assert rejected.returncode == 2 and "no bound static VU1 inventory" in rejected.stderr
        # The ordinary fixture bundle has already been packed.
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                        "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=ON",
                        "-DMIPS_BUILD_R5900=ON", "-DMIPS_BUILD_R3000A=OFF",
                        "-DMIPS_BUILD_PS2_BACKEND=OFF", "-DMIPS_BUILD_PS2_BACKEND_LLVM=OFF",
                        "-DMIPS_BUILD_EE_ORC=OFF", "-DMIPS_BUILD_LLVM_TO_C=OFF",
                        "-DMIPS_BUILD_RAYLIB_LAUNCHER=OFF", "-DEE_ENABLE_WEBGPU=OFF",
                        "-DEE_ENABLE_RAYLIB_WINDOW=OFF",
                        "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(out / "vu1-objects.cmake")], check=True)
        subprocess.run(["cmake", "--build", str(build), "--parallel", "4", "--target",
                        "ee_game_runner", "ee_vu1_aot_fixture", "--", "-k", "0"], check=True)
        assert subprocess.check_output([str(runner), "--arithmetic-policy"], text=True).strip() == policy
        assert int(subprocess.check_output([str(runner), "--vu1-aot-abi"], text=True)) == abi
        subprocess.run([str(runner), "--help"], env=env, check=True, capture_output=True)
        wrong = subprocess.run([str(runner), "--help"],
                               env=dict(env, PS2_VU1_STATIC_IDENTITY="0" * 64),
                               capture_output=True, text=True)
        assert wrong.returncode == 2 and "identity differs" in wrong.stderr
        subprocess.run([str(runner), "--help"], env=dict(env, PS2_VU1_STATIC_IDENTITY="off"),
                       check=True, capture_output=True)
        static_run = root / "static-run"
        static_run.mkdir()
        replay = subprocess.run([str(fixture), "run-static", str(static_run)],
                                capture_output=True, text=True)
        assert replay.returncode == 0 and "PASS" in replay.stdout, (
            f"static VU1 replay exit={replay.returncode} "
            f"(0x{replay.returncode & 0xffffffff:08x})\n"
            + replay.stdout + replay.stderr)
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
