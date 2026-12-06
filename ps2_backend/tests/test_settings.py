"""Legacy settings conversion: preserve values without writing either settings file."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "tools_r5900"), str(ROOT / "tests_r5900/tools")]
from native_launcher_backend import legacy_settings_lines
from test_elf_patch_projection import fixture
from ps2_patch_catalogue import inspect_catalogue
from r5900_layout import game_identity


def reference(saved):
    lines = list(legacy_settings_lines(saved))
    return {key: bytes.fromhex(value).decode("utf-8")
            for key, value in (line.split("\t", 1) for line in lines[1:-1])}


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="native-settings-") as temp:
        root = Path(temp).resolve()
        path = root / "legacy.json"

        def invoke(saved, expected=None):
            raw = json.dumps(saved, ensure_ascii=False).encode("utf-8")
            path.write_bytes(raw)
            run = subprocess.run([str(cli), "migrate-settings", str(root), str(path)],
                                 capture_output=True, encoding="utf-8")
            assert run.returncode == 0, run
            result = json.loads(run.stdout)
            assert result == (reference(saved) if expected is None else expected), (saved, result)
            assert path.read_bytes() == raw
            assert not (root / "runtime").exists()

        for saved in [
            {},
            {"disc": "C:/Games/日本語", "patch_directory": "C:/patches", "card": "card.ps2",
             "executable": "runner.exe", "hybrid_bridge": "bridge.dll",
             "display_aspect": "Native pixels", "resolution_scale": "4x",
             "texture_upscale": "2x (Scale2x)", "deinterlace": "Bob (BFF)",
             "speed": "Unlimited", "hybrid_discovery": "064", "hybrid_idle": False,
             "mode": "Quick probe", "numeric": {"MAX_DISPATCHES": "100000"},
             "trace_ipu": True, "diagnostics": {"Trace V0 writes": "0x0:0x20"}},
            {"mode": "bad", "pad": "bad", "window": 1, "snapshot": False,
             "trace_ipu": "true", "trace_iop_sema": "128", "iop_aot": " ",
             "frame_dir": "frames", "frame_dir_enabled": False,
             "numeric": {"MAX_DISPATCHES": "20", "MAX_REPLAY_DISPATCHES": "30"},
             "disc": "bad\npath", "card": "x" * 8193, "hybrid_discovery": "129"},
            {"patch_launch_mode": "Unpatched (ORC JIT)", "tool": "Native runner",
             "pad": "Scripted", "pad_script": "1:2:cross", "iop_capture": "capture"},
        ]:
            invoke(saved)

        disc = root / "disc"
        disc.mkdir()
        elf = disc / "GAME.ELF"
        elf.write_bytes(fixture())
        (disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\GAME.ELF;1\n", encoding="ascii")
        patches = root / "patches"
        patches.mkdir()
        _, identity = game_identity(elf)
        (patches / (identity["crc"] + ".pnach")).write_text(
            "[Code]\npatch=1,EE,00100004,word,00000000\n"
            "[Data]\npatch=1,EE,00100021,byte,000000AA\n", encoding="ascii")
        catalogue = inspect_catalogue(elf, patches)
        assert catalogue is not None
        base = {"disc": str(disc), "patch_directory": str(patches),
                "patch_launch_mode": "Hybrid JIT", "patch_prepare_missing": True}
        for names in [["Data", "Code"], ["Unknown"], ["Code", "Code"]]:
            invoke({**base, "patch_preview_selections": {catalogue.key: names}})
        invoke({**base, "patch_preview_selections": {"0" * 129: ["Code"]}})
        saved = {"arguments": "--trace"}
        expected = reference({})
        expected["migration_note"] = "Saved Direct arguments require the legacy importer."
        invoke(saved, expected)

        for raw in [b"[]", b'{"disc":"one","disc":"two"}', b"{", b'{"disc":"\\ud800"}']:
            path.write_bytes(raw)
            run = subprocess.run([str(cli), "migrate-settings", str(root), str(path)],
                                 capture_output=True)
            assert run.returncode == 1 and not run.stdout, run
            assert path.read_bytes() == raw
    print("Legacy settings differential passed")


if __name__ == "__main__":
    main()
