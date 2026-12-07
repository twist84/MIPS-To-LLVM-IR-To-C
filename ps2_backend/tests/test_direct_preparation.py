"""Direct preparation argument partition and read-only IOP bootstrap inputs."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "tools_r5900"), str(ROOT / "tests_r5900/tools")]
from test_elf_patch_projection import fixture
from r5900_layout import game_identity
from test_iop_disc_catalog import make_test_elf, write_irx_import_fixture


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="direct-prepare-") as folder:
        root = Path(folder).resolve()
        disc = root / "disc"
        disc.mkdir()
        elf = disc / "GAME.ELF"
        elf.write_bytes(fixture())
        (disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\GAME.ELF;1\n", encoding="ascii")
        key, _ = game_identity(elf)
        work = root / "generated" / key / "ee"
        base = [str(elf), "--disc-folder", str(disc), "--functions=all"]
        boot = "Boot session"
        game = "Game runner (Python)"

        def invoke(tool, options, ok=True):
            run = subprocess.run([str(cli), "direct-preparation-plan", str(root), tool,
                                  *base, *map(str, options)], capture_output=True, encoding="utf-8")
            assert run.returncode == (0 if ok else 1), run
            assert not (root / "generated").exists() and not (root / "runtime").exists()
            if not ok:
                assert not run.stdout, run
                return None
            plan = json.loads(run.stdout)
            assert plan["runtime_launch_allowed"] is False
            assert Path(plan["work"]) == work
            assert Path(plan["elf"]) == elf
            return plan

        # Native launcher preview selects the requested configuration, not
        # a stale root executable or a legacy Python command.
        build = root / "Build with spaces"
        build.mkdir()
        suffix = ".exe" if sys.platform == "win32" else ""
        for directory in (build, build / "Debug"):
            directory.mkdir(exist_ok=True)
            for name in ("ee_recomp", "ee_game_runner"):
                (directory / (name + suffix)).write_bytes((directory.name + name).encode())
        (build / "CMakeCache.txt").write_text("CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release\n")
        compiler = root / ("clang++" + suffix)
        compiler.write_bytes(b"compiler")
        session = root / "not-created" / "replay"
        raw = [*base, "--build-dir=" + str(build), "--config=Debug", "--trace"]
        wrapper = ["--direct-arg=" + arg for arg in raw] + ["--aspect", "16:9"]
        preview = subprocess.run([str(cli), "direct-preparation-preview", str(root), game,
                                  str(cli), str(compiler), str(session), *wrapper],
                                 capture_output=True, text=True, encoding="utf-8")
        assert preview.returncode == 0, preview.stderr
        records = preview.stdout.splitlines()
        assert records[0] == "MIPS_DIRECT_ARGV_V1" and records[-1] == "END"
        runner = build / "Debug" / ("ee_game_runner" + suffix)
        recomp = build / "Debug" / ("ee_recomp" + suffix)
        expected = [str(cli), "run-direct-game-stream", str(root), str(recomp),
                    str(root / "r5900"), str(root / "tools_r5900"), str(compiler),
                    str(runner), hashlib.sha256(runner.read_bytes()).hexdigest(), str(session), *wrapper]
        assert bytes.fromhex(records[1]).decode("utf-8") == subprocess.list2cmdline(expected)
        assert not session.parent.exists()
        assert not (root / "generated").exists() and not (root / "runtime").exists()
        help_result = subprocess.run([str(cli), "direct-preparation-help", boot],
                                     capture_output=True, text=True, encoding="utf-8")
        assert help_result.returncode == 0 and "Native C++23" in help_result.stdout
        assert "--auto-expand-table" in help_result.stdout
        runner.unlink()
        denied = subprocess.run([str(cli), "direct-preparation-preview", str(root), game,
                                 str(cli), str(compiler), str(session), *wrapper], capture_output=True)
        assert denied.returncode != 0 and not session.parent.exists()

        plan = invoke(game, ["--link-only", "--emit-opt=5", "--emit-jobs", "3",
                             "--relink-existing", "--work-dir", work])
        assert plan["link_only"] and plan["relink_existing"] and not plan["no_recompile"]
        assert plan["profile"] == 5 and plan["workers"] == 3 and plan["final_arguments"] == []
        plan = invoke(game, ["--auto-expand=3", "--auto-expand-table=0",
                             "--max-dispatches=55", "--loop-budget=10", "--loop-yield-resumes=1",
                             "--gs-webgpu-window", "--speed-percent=50", "--trace"])
        assert plan["miss_budget"] == plan["final_miss_budget"] == 3
        assert "--memcard-discard-writes" in plan["final_arguments"]
        assert "--max-dispatches=55" in plan["final_arguments"]
        assert "--speed-percent=50" in plan["final_arguments"]
        assert not plan["pending"]

        irx = root / "IRX"
        irx.mkdir()
        first = irx / "provider.irx"
        second = irx / "consumer module.irx"
        first.write_bytes(b"provider")
        second.write_bytes(b"consumer")
        manifest = irx / "ordered.txt"
        raw = b"\xef\xbb\xbf# provider first\r\nprovider.irx\r\n\nconsumer module.irx\n"
        manifest.write_bytes(raw)
        plan = invoke(boot, ["--iop-irx-list", manifest, "--iop-start-all", "--iop-quantum=123",
                             "--expansion-passes=3", "--expansion-per-pass=5",
                             "--max-expansion-dispatches=10", "--max-replay-dispatches=20",
                             "--gs-webgpu-window", "--gs-webgpu-snapshot", root / "image.ppm",
                             "--no-iop-catalog", "--auto-expand-table=0"])
        assert plan["expansion_passes"] == 3 and plan["miss_budget"] == 5
        assert plan["final_miss_budget"] == 5 and not plan["pending"]
        for args in (plan["expansion_arguments"], plan["final_arguments"]):
            assert [a for a in args if a.startswith("--iop-irx=")] == [
                "--iop-irx=" + str(first), "--iop-irx=" + str(second)]
            assert "--iop-start-all" in args and "--iop-quantum=123" in args
        assert "--max-dispatches=10" in plan["expansion_arguments"]
        assert "--max-dispatches=20" in plan["final_arguments"]
        assert "--gs-webgpu-window" not in plan["expansion_arguments"]
        assert "--gs-webgpu-window" in plan["final_arguments"]
        assert "--trace" not in plan["expansion_arguments"] and "--trace" in plan["final_arguments"]
        assert manifest.read_bytes() == raw

        quick = invoke(boot, ["--quick-probe", "--iop-irx", first, "--iop-irx", second])
        assert quick["quick_probe"] and quick["final_arguments"] == []
        assert not quick["pending"] and quick["auto_expand_table"] == 24
        assert quick["iop_catalogue_enabled"]
        for options in [
            ["--no-recompile", "--relink-existing"], ["--link-only", "--auto-expand=1"],
            ["--auto-expand=129"], ["--emit-jobs=0"], ["--timeout-seconds=3601"],
            ["--loop-yield-resumes=1"], ["--work-dir", root / "custom"],
            ["--report", elf], ["--report", work / "danger.json"],
            ["--report", root / "same", "--gs-snapshot", root / "same"],
            ["--iop-start-all"], ["--iop-irx-list", manifest, "--iop-irx", first],
            ["--replay-after-expand"], ["--pdb"], ["--unknown"],
            ["--trace-instructions-window=0x10:0x20"], ["--kernel-ram", first],
            ["--max-dispatches=1", "--max-dispatches=2"],
        ]:
            invoke(game, options, False)
        invoke(boot, ["--quick-probe", "--gs-webgpu-window"], False)
        invoke(boot, ["--iop-auto-irx=provider.irx"], False)
        invoke(boot, ["--iop-auto-irx=provider.irx", "--no-iop-catalog"], False)
        invoke(boot, ["--iop-auto-irx=provider.irx", "--iop-irx", first], False)
        for invalid in (b"# no modules\n", b"missing.irx\n", b"\xff\n"):
            manifest.write_bytes(invalid)
            invoke(game, ["--iop-irx-list", manifest], False)

        # Explicitly requested discovered names preserve caller order.
        elf.write_bytes(make_test_elf([r"cdrom0:\FIRST.IRX;1", r"cdrom0:\SECOND.IRX;1"]))
        key, _ = game_identity(elf)
        work = root / "generated" / key / "ee"
        first_auto = disc / "first.irx"
        second_auto = disc / "second.irx"
        write_irx_import_fixture(first_auto)
        write_irx_import_fixture(second_auto)
        auto = invoke(boot, ["--auto-expand-table=0", "--iop-auto-irx=SECOND.IRX",
                             "--iop-auto-irx=FIRST.IRX"])
        assert not auto["pending"] and auto["iop_catalogue"]["resolved_count"] == 2
        for args in (auto["expansion_arguments"], auto["final_arguments"]):
            assert [arg for arg in args if arg.startswith("--iop-irx=")] == [
                "--iop-irx=" + str(second_auto), "--iop-irx=" + str(first_auto)]
    print("Native Direct preparation planning passed")


if __name__ == "__main__":
    main()
