"""Regenerate selected EE source modules with explicit CLI pilot flags.

Only byte-identical regenerated controls and unchanged guest ownership
may be admitted. The original production cache is read-only.
"""
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

SOURCE_MODES = {"source-cop1": 1, "source-vu0": 2, "source-accounting": 4,
                "source-combined": 7}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def owner(fn):
    def address(x):
        return int(x, 0) if isinstance(x, str) else int(x)
    return (address(fn["vaddr"]), fn["host_symbol"],
            tuple(address(x) for x in fn["block_pcs"]))


def regenerate(recompiler, elf, baseline_ir, selected, mode, meta):
    if recompiler is None or elf is None:
        raise ValueError("source pilot requires --recompiler and --elf")
    recompiler, elf = recompiler.resolve(strict=True), elf.resolve(strict=True)
    recomp_hash, elf_hash = digest(recompiler.read_bytes()), digest(elf.read_bytes())
    baseline = {Path(fn["ir_path"]).name: fn for fn in meta["functions"]}
    changed, evidence = {}, {}
    names = sorted(selected)
    # Keep discovery batches deterministic and below the executable's cap.
    with tempfile.TemporaryDirectory(prefix="ee-source-pilot-") as directory:
        root = Path(directory)
        for first in range(0, len(names), 128):
            batch = names[first:first + 128]
            pcs = ",".join(hex(owner(baseline[name])[0]) for name in batch)
            dirs = [root / (str(first) + "-" + arm) for arm in ("control", "candidate")]
            for folder, mask in zip(dirs, (0, SOURCE_MODES[mode])):
                folder.mkdir()
                command = [str(recompiler), str(elf), str(folder), "--functions=" + pcs,
                           "--execution-pilots=" + str(mask)]
                # Discovery snapshots are immutable inputs. Copy rather
                # than allowing a recompiler to write into production.
                cache = baseline_ir / "ee_discovery_cache.bin"
                if cache.is_file():
                    copy = folder / "input-discovery.bin"
                    copy.write_bytes(cache.read_bytes())
                    command.append("--discovery-cache=" + str(copy))
                subprocess.run(command, check=True)
            metadata = []
            for folder in dirs:
                functions = json.loads((folder / "ee_functions.json").read_bytes())["functions"]
                metadata.append({Path(fn["ir_path"]).name: fn for fn in functions})
            for name in batch:
                a, b = (folder / name for folder in dirs)
                if (name not in metadata[0] or name not in metadata[1] or
                        not a.is_file() or not b.is_file()):
                    evidence[name] = {"status": "missing-regenerated-owner"}
                    continue
                if (owner(metadata[0][name]) != owner(baseline[name]) or
                        owner(metadata[1][name]) != owner(baseline[name])):
                    evidence[name] = {"status": "ownership-differs"}
                    continue
                before, after = a.read_bytes(), b.read_bytes()
                row = {"control_sha256": digest(before), "candidate_sha256": digest(after)}
                if before != selected[name]:
                    row["status"] = "control-ir-differs"
                elif before == after:
                    row["status"] = "unchanged"
                else:
                    row["status"] = "eligible"
                    changed[name] = after
                evidence[name] = row
    if (digest(recompiler.read_bytes()) != recomp_hash or
            digest(elf.read_bytes()) != elf_hash):
        raise ValueError("recompiler or ELF changed during regeneration")
    return changed, {"mask": SOURCE_MODES[mode], "recompiler_sha256": recomp_hash,
                     "elf_sha256": elf_hash, "modules": evidence}
