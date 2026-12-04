"""Content-addressed sparse native patch libraries.

Never install these libraries into the original AOT cache or invoke their
whole-game dispatcher. Original and projected partitions are linked separately.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


SCHEMA = "ee-patch-aot-overlay-build-v1"
TOOLS = Path(__file__).resolve().parent
SOURCE = TOOLS.parent / "r5900"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def key(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":"),
                                     ensure_ascii=True).encode("ascii")).hexdigest()


def checked(root, name):
    path = root / name
    if not path.is_file() or path.is_symlink() or path.resolve(strict=True) != path.absolute():
        raise ValueError("missing or redirected sparse overlay file: " + name)
    return path


def overlay_inventory(records):
    if not 1 <= len(records) <= 128:
        raise ValueError("invalid sparse overlay owner count")
    entries = [r["entry"] for r in records]
    if entries != sorted(set(entries)):
        raise ValueError("duplicate or unordered sparse overlay owners")
    arms = {"projected": [], "original": []}
    for record in records:
        entry = record["entry"]
        if type(entry) is not int or not 0 < entry <= 0xfffffffc or entry & 3:
            raise ValueError("invalid sparse overlay entry")
        for name, arm, prefix in (("projected", record, "owner"),
                                  ("original", record.get("original_pair"), "original")):
            if arm is None:
                continue
            blocks = arm["blocks"]
            words = {pc for pc, _ in arm["words"]}
            if (not blocks or blocks != sorted(set(blocks)) or entry not in blocks or
                    not set(blocks) <= words):
                raise ValueError("invalid sparse overlay block partition")
            if name == "original" and blocks != record["blocks"]:
                raise ValueError("sparse overlay paired block partition differs")
            symbol = f"ee_fn_{entry:08x}"
            arms[name].append({"entry": entry, "symbol": symbol,
                               "blocks": blocks, "ir_sha256": arm["ir_sha256"],
                               "source": f"{prefix}-{entry:08x}/module.ll"})
    for rows in arms.values():
        blocks = [pc for row in rows for pc in row["blocks"]]
        if len(blocks) != len(set(blocks)):
            raise ValueError("overlapping sparse overlay dispatch partition")
    return {name: rows for name, rows in arms.items() if rows}


def build_identity(stage_inputs, stage_files, arms, opt):
    from link_native_objects import link_toolchain_identity
    from verify_ir import llvm
    import llvmlite
    if opt not in range(4) or os.environ.get("PS2_NATIVE_ALU_CERTIFICATES") == "1":
        raise ValueError("sparse overlay requires portable O0-O3 and no ALU certificates")
    sources = sorted(path for folder in ("include", "src/runtime", "src/ee")
                     for path in (SOURCE / folder).rglob("*")
                     if path.is_file() and path.suffix.lower() in (".h", ".hpp", ".c", ".cpp", ".inc"))
    return {"schema": SCHEMA, "stage": key(stage_inputs), "stage_files": stage_files,
            "arms": arms, "optimization_level": opt,
            "llvm_version": ".".join(map(str, llvm.llvm_version_info)),
            "llvmlite_version": llvmlite.__version__, "target": llvm.get_default_triple(),
            "link_toolchain": link_toolchain_identity(data_dispatch=True),
            # Native overlay tooling is independent from the IR stage key.
            "tooling": {name: digest(TOOLS / name) for name in (
                "ee_patch_aot_overlay.py", "verify_ir.py", "link_native_objects.py",
                "patch_cache_store.py", "recovery_metrics.py", "shared_ee_ir.py",
                "r5900_layout.py", "ee_hot_layout.py", "native_alu_certificate.py")},
            "sources": {path.relative_to(SOURCE).as_posix(): digest(path) for path in sources}}


def run_checked(command):
    result = subprocess.run([str(arg) for arg in command], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=180, check=False)
    if result.returncode:
        output = result.stdout.decode("utf-8", errors="replace")
        raise ValueError("sparse overlay build failed: " + output[-12000:])


def library_name(arm):
    suffix = ".dll" if sys.platform == "win32" else ".dylib" if sys.platform == "darwin" else ".so"
    return arm + suffix


def emit_arm(stage, scratch, candidate, name, rows, opt):
    folder = scratch / name
    ir = folder / "ir"
    ir.mkdir(parents=True)
    functions = []
    expected = {}
    for row in rows:
        filename = row["symbol"] + ".ll"
        target = ir / filename
        shutil.copyfile(checked(stage, row["source"]), target)
        if digest(target) != row["ir_sha256"]:
            raise ValueError("sparse overlay IR changed during copy")
        expected[filename] = row["ir_sha256"]
        functions.append({"name": row["symbol"], "host_symbol": row["symbol"],
                          "vaddr": hex(row["entry"]), "block_pcs": list(map(hex, row["blocks"])),
                          "ir_path": filename})
    metadata = ir / "ee_functions.json"
    metadata.write_text(json.dumps({"entry_point": hex(rows[0]["entry"]),
                                    "function_count": len(rows),
                                    "functions_discovered": len(rows),
                                    "functions": functions}, indent=2) + "\n", encoding="utf-8")
    objects = folder / "objects"
    run_checked([sys.executable, TOOLS / "verify_ir.py", ir / "*.ll",
                 f"--emit-dir={objects}", f"--emit-opt={opt}", "--jobs=1"])
    manifest = json.loads((objects / "objects.json").read_text(encoding="utf-8"))
    emitted = manifest["objects"]
    if (not manifest.get("complete") or manifest.get("optimization_level") != opt or
            len(emitted) != len(rows) or
            {Path(item["input"]).name: item["ir_sha256"] for item in emitted} != expected):
        raise ValueError("sparse overlay emitted object inventory differs")
    library = folder / library_name(name)
    run_checked([sys.executable, TOOLS / "link_native_objects.py", metadata, objects,
                 library, "--source-root", SOURCE, "--data-dispatch"])
    receipt = library.with_suffix(library.suffix + ".link.json")
    link = json.loads(receipt.read_text(encoding="utf-8"))
    if (not link.get("complete") or link.get("function_count") != len(rows) or
            link.get("object_count") != len(rows) or link.get("library_sha256") != digest(library) or
            link.get("library_size_bytes") != library.stat().st_size or
            link.get("target_triple") != manifest.get("target_triple")):
        raise ValueError("sparse overlay link receipt differs")
    # Retain only the linked library, not projected ELF, IR, objects or linker scratch.
    shutil.copyfile(library, candidate / library.name)


def validate_generation(folder, inputs):
    if not folder.is_dir() or folder.resolve(strict=True) != folder.absolute():
        raise ValueError("redirected sparse overlay generation")
    manifest = json.loads(checked(folder, "manifest.json").read_text(encoding="utf-8"))
    if (manifest.get("schema") != SCHEMA or manifest.get("inputs") != inputs or
            manifest.get("key") != key(inputs) or folder.name != key(inputs)):
        raise ValueError("sparse overlay identity differs")
    files = manifest["libraries"]
    expected = {library_name(name) for name in inputs["arms"]}
    if set(files) != expected or {p.name for p in folder.iterdir()} != expected | {"manifest.json"}:
        raise ValueError("sparse overlay file inventory differs")
    for name, record in files.items():
        path = checked(folder, name)
        if record != {"sha256": digest(path), "size_bytes": path.stat().st_size}:
            raise ValueError("sparse overlay library hash differs: " + name)
    return files


def build_sparse_overlay(stage, records, cache_root, stage_inputs, stage_files, opt, validate):
    started = time.monotonic()
    arms = overlay_inventory(records)
    inputs = build_identity(stage_inputs, stage_files, arms, opt)
    timing = {"initial_identity": time.monotonic() - started}
    destination = cache_root / key(inputs)
    hit = destination.exists() or destination.is_symlink()
    def validate_inputs():
        phase = time.monotonic()
        validate()
        timing["source_validation"] = time.monotonic() - phase
        phase = time.monotonic()
        if build_identity(stage_inputs, stage_files, arms, opt) != inputs:
            raise ValueError("sparse overlay inputs changed")
        timing["final_identity"] = time.monotonic() - phase

    if hit:
        phase = time.monotonic()
        files = validate_generation(destination, inputs)
        timing["generation_validation"] = time.monotonic() - phase
        validate_inputs()
    else:
        cache_root.mkdir(parents=True, exist_ok=True)
        if cache_root.resolve(strict=True) != cache_root.absolute():
            raise ValueError("redirected sparse overlay cache")
        with tempfile.TemporaryDirectory(prefix=".pending-", dir=cache_root) as temporary:
            scratch = Path(temporary)
            candidate = scratch / destination.name
            candidate.mkdir()
            phase = time.monotonic()
            for name, rows in arms.items():
                emit_arm(stage, scratch, candidate, name, rows, opt)
            timing["native_build"] = time.monotonic() - phase
            files = {path.name: {"sha256": digest(path), "size_bytes": path.stat().st_size}
                     for path in candidate.iterdir()}
            manifest = {"schema": SCHEMA, "key": destination.name, "inputs": inputs,
                        "libraries": files}
            (candidate / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n",
                                                     encoding="utf-8")
            validate_inputs()
            phase = time.monotonic()
            validate_generation(candidate, inputs)
            timing["generation_validation"] = time.monotonic() - phase
            if destination.exists() or destination.is_symlink():
                raise ValueError("sparse overlay publication collision")
            candidate.rename(destination)
    return {"path": str(destination), "hit": hit, "optimization_level": opt,
            "projected_owners": len(arms["projected"]),
            "original_paired_owners": len(arms.get("original", [])),
            "libraries": files, "library_bytes": sum(row["size_bytes"] for row in files.values()),
            "seconds": time.monotonic() - started, "phase_seconds": timing,
            "runtime_qualified": False}


def copy_private_overlay(result, destination):
    """Copy only the hash-verified libraries to the isolated runner session."""
    source = Path(result["path"])
    files = result["libraries"]
    expected = {library_name("projected")}
    if result["original_paired_owners"]:
        expected.add(library_name("original"))
    if set(files) != expected:
        raise ValueError("private sparse overlay partition differs")
    destination.mkdir()
    for name, record in files.items():
        path = checked(source, name)
        target = destination / name
        shutil.copyfile(path, target)
        if record != {"sha256": digest(target), "size_bytes": target.stat().st_size}:
            raise ValueError("private sparse overlay library hash differs: " + name)
