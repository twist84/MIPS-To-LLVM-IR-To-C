"""Real ELF lowering and dispatch through the source-bound native generation."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools_r5900"), str(ROOT / "tests_r5900/tools")]
from test_recomp_discovery_cache import make_elf
import run_game
import shared_ee_ir


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    cli, recomp = (Path(p).resolve() for p in sys.argv[1:3])
    compiler = Path(sys.argv[3]).absolute()
    source = ROOT / "r5900"
    tools = ROOT / "tools_r5900"

    def run(args):
        return subprocess.run([str(a) for a in args], check=True, capture_output=True,
                              encoding="utf-8", errors="replace", timeout=300).stdout

    with tempfile.TemporaryDirectory(prefix="native-generation-") as temp:
        root = Path(temp).resolve()
        elf = root / "fixture.elf"
        make_elf(elf)
        image = bytearray(elf.read_bytes())
        for offset, word in ((0x108, 0x03e08021), (0x10c, 0x0c040010),
                             (0x110, 0x24840001), (0x114, 0x00441021),
                             (0x118, 0x0200f821), (0x11c, 0x03e00008),
                             (0x120, 0x24420001)):
            struct.pack_into("<I", image, offset, word)
        elf.write_bytes(image)
        work = root / "ee"
        ir = work / "ir"
        run([recomp, elf, ir])
        meta = ir / "ee_functions.json"
        shared_ee_ir.normalize_metadata(meta, elf)
        metadata = json.loads(meta.read_text(encoding="utf-8"))
        hashes = {fn["ir_path"]: digest(ir / fn["ir_path"]) for fn in metadata["functions"]}
        shared_ee_ir.publish(meta, run_game.ir_generation_inputs(elf, source), hashes)
        provenance = ir / ".shared-ir-provenance.json"
        original_meta, original_provenance = meta.read_bytes(), provenance.read_bytes()
        exe = root / "dispatch.exe"
        flags = ["--rtlib=compiler-rt", "-fms-runtime-lib=dll", "-fuse-ld=lld",
                 "-Wl,/STACK:8388608"] if sys.platform == "win32" else ["-ldl"]
        run([compiler, "-std=c++23", "-O2", "-I", source / "include",
             "-I", source / "include/ee", "-I", source / "src/runtime",
             ROOT / "tests_llvm_to_c/ee_link_driver.cpp", *flags, "-o", exe])
        args = [cli, "prepare-generation", elf, meta, recomp, source, tools, compiler]
        transcript = None
        with shared_ee_ir.ir_lock(work):
            blocked = root / "blocked"
            result = subprocess.run([str(a) for a in [*args, blocked, 2, 2]], capture_output=True)
            assert result.returncode != 0 and b"lock" in result.stderr and not blocked.exists()
        for profile in (0, 2, 5):
            dest = root / f"generation-{profile}"
            receipt = json.loads(run([*args, dest, profile, 2]))
            assert receipt == json.loads((dest / "generation.json").read_text())
            assert receipt["inputs"]["ir_hashes"] == hashes
            assert receipt["inputs"]["map_sha256"] == shared_ee_ir.map_digest(metadata)
            assert receipt["profile"] == profile and not receipt["runtime_launch_allowed"]
            library = dest / receipt["library"]
            assert digest(library) == receipt["library_sha256"]
            output = run([exe, library])
            assert len(output.splitlines()) == 64
            if transcript is None:
                transcript = output
            else:
                assert output == transcript, f"profile {profile} dispatch diverged"
        def select(command, profile, *extra, ok=True):
            result = subprocess.run([str(a) for a in [cli, command, elf, meta, recomp,
                source, tools, compiler, root, profile, *extra]], capture_output=True,
                encoding="utf-8", errors="replace")
            assert result.returncode == (0 if ok else 1), result
            return json.loads(result.stdout) if ok else None

        first, second = root / "generation-0", root / "generation-2"
        active = root / "native-active.json"
        select("activate-generation", 0, first.name, digest(first / "generation.json"))
        saved = active.read_bytes()
        assert select("check-active", 0)["pointer"]["generation"] == first.name
        select("activate-generation", 2, second.name, "0" * 64, ok=False)
        assert active.read_bytes() == saved
        with shared_ee_ir.ir_lock(work):
            select("activate-generation", 2, second.name, digest(second / "generation.json"), ok=False)
        assert active.read_bytes() == saved
        select("activate-generation", 2, second.name, digest(second / "generation.json"))
        assert select("check-active", 2)["pointer"]["generation"] == second.name
        saved = active.read_bytes()
        linked = json.loads((first / "generation.json").read_text())
        library = first / linked["library"]
        original = library.read_bytes()
        library.write_bytes(b"corrupted")
        select("activate-generation", 0, first.name, digest(first / "generation.json"), ok=False)
        assert active.read_bytes() == saved
        library.write_bytes(original)
        select("activate-generation", 0, first.name, digest(first / "generation.json"))
        assert select("check-active", 0)["pointer"]["generation"] == first.name
        # Corrupt provenance history without changing the ELF or IR.
        stale = json.loads(original_provenance)
        stale["history"][stale["metadata_sha256"]]["map"] = "0" * 64
        provenance.write_text(json.dumps(stale))
        bad = root / "stale"
        result = subprocess.run([str(a) for a in [*args, bad, 2, 2]], capture_output=True)
        assert result.returncode != 0 and not bad.exists()
        provenance.write_bytes(original_provenance)
        assert meta.read_bytes() == original_meta
        assert not (work / "translation-cache.json").exists()
    print("source-bound real EE dispatch: 192/192 executions; exact cross-profile transcripts")


if __name__ == "__main__":
    main()
