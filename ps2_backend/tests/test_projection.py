"""Compare native projection analysis, normalization and catalogue preview."""
from dataclasses import asdict
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "tools_r5900"), str(ROOT / "tests_r5900/tools")]
from test_elf_patch_projection import fixture
from common.elf_patch_projection import analyze_projection, normalize_executable_writes
from common.ps2_patches import parse_pnach, select_groups
from ps2_patch_catalogue import inspect_catalogue, preview_selection, partition_mixed_selection
from project_ps2_patches import projection_report
from r5900_layout import game_identity
from native_launcher_backend import catalogue_lines


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0
    with tempfile.TemporaryDirectory(prefix="native-projection-") as temp:
        root = Path(temp)
        elf = root / "game.elf"
        pnach = root / "test.pnach"

        def invoke(command, args, expected=None, ok=True):
            nonlocal count
            run = subprocess.run([str(cli), command, *map(str, args)], capture_output=True,
                                 encoding="utf-8", errors="replace")
            assert run.returncode == (0 if ok else 1), (command, args, run)
            if ok:
                assert json.loads(run.stdout) == expected, (run.stdout, expected)
            else:
                assert not run.stdout, run
            count += 1

        def projection(command, data, raw, names):
            elf.write_bytes(data)
            pnach.write_bytes(raw)
            try:
                writes = select_groups(parse_pnach(raw), names)
                if command == "projection":
                    expected = analyze_projection(data, writes)
                else:
                    normalized, spans = normalize_executable_writes(data, writes)
                    expected = {"writes": [asdict(write) for write in normalized], "spans": spans}
            except ValueError:
                invoke(command, [elf, pnach, *names], ok=False)
            else:
                invoke(command, [elf, pnach, *names], expected)
            assert elf.read_bytes() == data and pnach.read_bytes() == raw

        base = fixture()
        word = b"[A]\npatch=1,EE,00100004,word,3C033F10\n"
        for data, raw in [
            (base, word),
            (base, b"[A]\npatch=1,EE,00100020,word,00000000\npatch=1,EE,00200000,word,00000000\n"),
            (fixture([(1, 0x140, 0x100004, 0x100004, 8, 8, 5, 4)]), word),
            (fixture([(1, 0x104, 0x200000, 0x200000, 8, 8, 5, 4)]), word),
            (fixture([(1, 0, 0x200000, 0x200000, 8, 8, 4, 4)]),
             b"[A]\npatch=1,EE,00200000,word,00000000\n"),
            (fixture([(1, 0x180, 0x200002, 0x200002, 6, 6, 5, 4)]),
             b"[A]\npatch=1,EE,00200000,word,00000000\n"),
            (base, b"[A]\npatch=1,EE,00100001,word,00000000\n"),
            (base, b"[A]\npatch=1,EE,00100006,word,C4B4AC60\n"),
            (base, b"[A]\npatch=1,EE,00100004,byte,00000010\npatch=1,EE,00100005,byte,00000042\n"),
            (base, b"[A]\npatch=1,EE,00100004,byte,00000010\npatch=0,EE,00100005,byte,00000042\n"),
            (base, b"[A]\npatch=1,EE,0010001F,short,00000000\n"),
            (base, b"[A]\npatch=1,EE,00100004,byte,00000010\npatch=1,EE,00100004,byte,00000020\n"),
            (fixture([(1, 0x180, 0x200000, 0x200000, 16, 16, 6, 4)]),
             b"[A]\npatch=1,EE,00200000,word,00000000\n"),
            (b"", word), (base[:100], word), (base[:0x105], word),
        ]:
            for command in ("projection", "normalize"):
                projection(command, data, raw, ["A"])
        projection("normalize", base, word, [])
        projection("projection", base, word, [])
        elf.write_bytes(base)
        _, identity = game_identity(elf)
        path = root / (identity["crc"] + ".pnach")
        invoke("catalogue", [elf, root], None)
        raw = (b"[code]\nauthor=Author\ngsaspectratio=16:9\npatch=1,EE,00100004,word,00000000\n"
               b"[data]\npatch=1,EE,00100021,byte,000000AA\n"
               b"[mixed]\npatch=1,EE,00100008,word,00000000\npatch=1,EE,00100024,word,00000000\n"
               b"[empty]\n[boot]\npatch=0,EE,0010000C,word,00000000\n"
               b"[timing]\npatch=0,EE,00100028,word,00000000\n"
               b"[overlap]\npatch=1,EE,00100021,byte,000000BB\n"
               b"[Widescreen 21:9]\npatch=1,EE,00100010,word,00000000\n"
               b"[Widescreen 32:9]\npatch=1,EE,00100014,word,00000000\n"
               b"[Native progressive 480p]\npatch=1,EE,00100018,word,00000000\n"
               b"[No Interlacing]\npatch=1,EE,0010001C,word,00000000\n"
               b"[Native progressive 640x480 - Widescreen 21:9]\npatch=1,EE,00100030,byte,00000000\n")
        path.write_bytes(raw)
        catalogue = inspect_catalogue(elf, root)
        expected = asdict(catalogue)
        expected["path"] = str(expected["path"])
        expected["key"] = catalogue.key
        invoke("catalogue", [elf, root], expected)
        for names in [[], ["data", "code"], ["boot"], ["mixed"], ["empty"], ["timing"],
                      ["data", "overlap"], ["code", "code"], ["missing"],
                      ["Widescreen 21:9", "Widescreen 32:9"],
                      ["Native progressive 480p", "No Interlacing"],
                      ["Widescreen 21:9", "Native progressive 480p"],
                      ["Native progressive 640x480 - Widescreen 21:9", "Widescreen 32:9"]]:
            try:
                preview = preview_selection(catalogue, names)
            except ValueError:
                invoke("catalogue-preview", [elf, root, *names], ok=False)
            else:
                invoke("catalogue-preview", [elf, root, *names], preview)
        for code, ram in [(["mixed"], []), (["code"], ["data"]), ([], ["data"]),
                          (["data"], []), ([], ["code"]), (["mixed"], ["mixed"]),
                          (["timing"], []), ([], [])]:
            try:
                selected, writes, mixed = partition_mixed_selection(base, catalogue.patch, code, ram)
            except ValueError:
                invoke("partition", [elf, path, *code, "--", *ram], ok=False)
            else:
                invoke("partition", [elf, path, *code, "--", *ram],
                       {"executable": asdict(selected), "ram": [asdict(w) for w in writes], "mixed": mixed})
        for mode in ("audit", "normalized-audit", "project", "normalized-project"):
            for names in (["code"], ["data"], ["mixed"], ["boot"], [], ["timing"]):
                try:
                    report, _ = projection_report(base, catalogue.patch, names,
                        normalize=mode.startswith("normalized-"), project=mode.endswith("project"))
                except ValueError:
                    invoke("projection-report", [elf, path, mode, *names], ok=False)
                else:
                    invoke("projection-report", [elf, path, mode, *names], report)
        assert elf.read_bytes() == base and path.read_bytes() == raw

        # Exercise the exact existing launcher transport through BOOT2, not
        # just the lower-level JSON catalogue. No runtime artifacts created.
        disc = root / "Disc with spaces"
        disc.mkdir()
        boot = disc / "GAME.ELF"
        boot.write_bytes(base)
        (disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\\\GAME.ELF;1\n", encoding="ascii")
        missing = disc / "patches"
        missing.mkdir()
        command = [str(cli), "launcher-catalogue", str(disc), str(missing)]
        denied = subprocess.run(command, capture_output=True)
        assert denied.returncode == 1 and not denied.stdout, denied
        count += 1
        launcher_raw = raw + ("[Café: réglage]\ndescription=Échelle\t2x\n"
                              "patch=1,EE,00100034,byte,00000001\n").encode("utf-8")
        launcher_path = missing / path.name
        launcher_path.write_bytes(launcher_raw)
        reference = inspect_catalogue(boot, missing)
        result = subprocess.run(command, capture_output=True, encoding="utf-8", errors="strict")
        assert result.returncode == 0, result
        assert result.stdout == "\n".join(catalogue_lines(reference)) + "\n", result
        assert launcher_path.read_bytes() == launcher_raw and boot.read_bytes() == base
        assert sorted(item.name for item in disc.iterdir()) == ["GAME.ELF", "SYSTEM.CNF", "patches"]
        count += 1
        (disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\\\MISSING.ELF;1\n", encoding="ascii")
        denied = subprocess.run(command, capture_output=True)
        assert denied.returncode == 1 and not denied.stdout, denied
        count += 1
    print(f"native ELF projection/catalogue: {count} differential cases passed")


if __name__ == "__main__":
    main()
