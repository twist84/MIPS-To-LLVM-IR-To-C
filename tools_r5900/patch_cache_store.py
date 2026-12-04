"""Content-addressed storage for completed matched PS2 patch inventories.

Existing metadata and object manifests remain byte-identical. A storage index
binds logical filenames to exact content in the same game's shared store.
There are no symlinks, hardlinks or implicit search of other generations.
Never point a mutable compiler output directory at the store.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import tempfile

INDEX = "shared-modules.json"
SCHEMA = "ps2-shared-modules-v1"
STORE = ".shared-modules"
KINDS = {"ir": (".ll", "ee_functions.json"), "objects": (".o", "objects.json")}
HEX = re.compile(r"[0-9a-f]{64}\Z")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    with path.open("rb") as stream:
        result = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(block)
        return result.hexdigest()


def ordinary(path):
    info = path.lstat()
    require(not stat.S_ISLNK(info.st_mode) and
            not getattr(info, "st_file_attributes", 0) & 0x400,
            f"redirected shared cache path: {path}")
    return info


def regular(path):
    require(stat.S_ISREG(ordinary(path).st_mode), f"not a regular file: {path}")
    return path


def directory(path):
    require(stat.S_ISDIR(ordinary(path).st_mode) and path.resolve(strict=True) == path,
            f"redirected cache directory: {path}")
    return path


def present(path):
    return path.exists() or path.is_symlink()


def scope(folder):
    folder = directory(folder)
    require(folder.name in KINDS and folder.parent.name in ("original", "projected") and
            re.fullmatch(r"matched-[0-9a-f]{24}", folder.parent.parent.name) and
            folder.parents[3].name == "patches" and folder.parents[4].name == "generated",
            f"not a matched patch inventory: {folder}")
    return directory(folder.parents[2])


def valid_name(name, kind):
    return (isinstance(name, str) and re.fullmatch(r"[A-Za-z0-9_.-]+", name) and
            name not in (".", "..") and Path(name).suffix == KINDS[kind][0])


def valid_hash(value):
    return isinstance(value, str) and HEX.fullmatch(value) is not None


def blob_path(game, kind, value):
    require(valid_hash(value) and kind in KINDS, "invalid shared content identity")
    return game / STORE / kind / value[:2] / (value + KINDS[kind][0])


def check_blob(path, game):
    for parent in reversed(path.parents):
        if parent == game or game in parent.parents:
            directory(parent)
    return regular(path)


def store_blob(game, kind, value, source):
    source = regular(source)
    require(digest(source) == value, f"source digest mismatch: {source}")
    path = blob_path(game, kind, value)
    for parent in reversed(path.parents):
        if game in parent.parents:
            parent.mkdir(exist_ok=True)
            directory(parent)
    if present(path):
        require(digest(check_blob(path, game)) == value, f"corrupt shared blob: {path}")
        return path, 0
    fd, name = tempfile.mkstemp(prefix=".pending-", dir=path.parent)
    temp = Path(name)
    try:
        with os.fdopen(fd, "wb") as out, source.open("rb") as inp:
            shutil.copyfileobj(inp, out, 1024 * 1024)
            out.flush()
            os.fsync(out.fileno())
        require(digest(temp) == value, f"shared blob copy mismatch: {source}")
        # A concurrent writer can only publish the same authenticated bytes.
        os.replace(temp, path)
        require(digest(check_blob(path, game)) == value, f"shared blob publication failed: {path}")
        return path, path.stat().st_size
    finally:
        temp.unlink(missing_ok=True)


def write_index(folder, modules):
    game = scope(folder)
    kind = folder.name
    require(modules and all(valid_name(name, kind) and valid_hash(value)
                            for name, value in modules.items()), "invalid shared inventory")
    for value in set(modules.values()):
        check_blob(blob_path(game, kind, value), game)
    marker = regular(folder / KINDS[kind][1])
    value = {"schema": SCHEMA, "kind": kind, "inventory_sha256": digest(marker),
             "modules": dict(sorted(modules.items()))}
    fd, name = tempfile.mkstemp(prefix=".index-", dir=folder)
    temp = Path(name)
    try:
        with os.fdopen(fd, "w", encoding="utf-8", newline="\n") as stream:
            json.dump(value, stream, indent=2)
            stream.write("\n")
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temp, folder / INDEX)
    finally:
        temp.unlink(missing_ok=True)


class View:
    """Resolve explicit refs; callers still authenticate actual bytes."""
    def __init__(self, folder):
        self.folder = folder
        self.modules = None
        marker = folder / INDEX
        if not present(marker):
            return
        self.game = scope(folder)
        self.kind = folder.name
        data = json.loads(regular(marker).read_text(encoding="utf-8"))
        require(data.get("schema") == SCHEMA and data.get("kind") == self.kind and
                data.get("inventory_sha256") == digest(regular(folder / KINDS[self.kind][1])),
                f"shared index does not match inventory: {marker}")
        modules = data.get("modules")
        require(isinstance(modules, dict) and modules and all(
            valid_name(name, self.kind) and valid_hash(value)
            for name, value in modules.items()), f"invalid shared index: {marker}")
        self.modules = modules

    def validate(self, expected):
        if self.modules is not None:
            require(self.modules == expected, f"shared inventory differs: {self.folder}")

    def resolve(self, name, expected=None):
        local = self.folder / name
        if self.modules is None:
            return local
        require(valid_name(name, self.kind) and name in self.modules and
                (expected is None or expected == self.modules[name]),
                f"unrecorded or mismatched shared module: {name}")
        value = self.modules[name]
        # Interrupted compaction may leave the original local file in place.
        # Never silently accept a different local override.
        if present(local):
            require(digest(regular(local)) == value, f"local module conflicts with shared index: {local}")
        return check_blob(blob_path(self.game, self.kind, value), self.game)


def hash_ir(folder, functions):
    view = View(folder)
    require(view.modules is not None, "not a shared IR inventory")
    names = [fn["ir_path"] for fn in functions]
    require(names and len(set(names)) == len(names) and
            all(valid_name(name, "ir") for name in names) and set(names) == set(view.modules),
            "shared IR ownership mismatch")
    require({p.name for p in folder.glob("*.ll")} <= set(names), "unowned local IR modules")
    result = {name: digest(view.resolve(name)) for name in names}
    view.validate(result)
    return result


def compact(folder, expected, *, apply=False, sizes=None, planned=None):
    """Validate before any deletion; a crash leaves either the local file or
    its fully published, verified blob and index. Return logical byte counts."""
    game = scope(folder)
    kind = folder.name
    require(expected and all(valid_name(name, kind) and valid_hash(value)
                             for name, value in expected.items()), "invalid inventory")
    view = View(folder)
    view.validate(expected)
    local_names = {p.name for p in folder.glob("*" + KINDS[kind][0])}
    require(local_names <= set(expected), f"unowned modules in {folder}")
    paths = {}
    for name, value in expected.items():
        path = regular(view.resolve(name, value))
        require(digest(path) == value and (sizes is None or path.stat().st_size == sizes[name]),
                f"module digest or size mismatch: {path}")
        paths[name] = path
    local_bytes = sum((folder / name).stat().st_size for name in local_names)
    new = {}
    for name, value in expected.items():
        path = blob_path(game, kind, value)
        if present(path):
            require(digest(check_blob(path, game)) == value, f"corrupt shared blob: {path}")
        else:
            key = (game, kind, value)
            if planned is None or key not in planned:
                new[value] = paths[name].stat().st_size
                if planned is not None:
                    planned.add(key)
    if not apply:
        return {"local_bytes": local_bytes, "new_blob_bytes": sum(new.values())}
    if view.modules is not None and not local_names:
        return {"local_bytes": 0, "new_blob_bytes": 0}
    written = 0
    for name, value in expected.items():
        _, size = store_blob(game, kind, value, paths[name])
        written += size
    write_index(folder, expected)
    current = View(folder)
    current.validate(expected)
    removed = 0
    for name in sorted(local_names):
        path = regular(folder / name)
        require(digest(path) == expected[name] and
                digest(current.resolve(name, expected[name])) == expected[name],
                f"module changed before pruning: {path}")
        removed += path.stat().st_size
        path.unlink()
    return {"local_bytes": removed, "new_blob_bytes": written}


def generation_inventories(generation):
    """Authenticate complete historical receipt and both full logical maps."""
    directory(generation)
    receipt = json.loads(regular(generation / "matched-comparison.json").read_text(encoding="utf-8"))
    key = hashlib.sha256(json.dumps(receipt["inputs"], sort_keys=True,
                                    separators=(",", ":")).encode()).hexdigest()
    require(receipt.get("schema") == "ps2-matched-patch-ir-v1" and
            receipt.get("complete") is True and receipt.get("runtime_executed") is False and
            receipt["key"] == key and generation.name == "matched-" + key[:24],
            "not a complete authenticated matched generation")
    native = receipt.get("native")
    for arm in ("original", "projected"):
        ir = generation / arm / "ir"
        scope(ir)
        row = receipt["arms"][arm]
        hashes = row["ir_sha256"]
        meta_path = regular(ir / "ee_functions.json")
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        require(digest(meta_path) == row["metadata_sha256"] and
                len(hashes) == row["modules"] == meta["function_count"] and
                {fn["ir_path"] for fn in meta["functions"]} == set(hashes),
                f"IR metadata differs: {ir}")
        yield ir, hashes, None
        if native is None:
            continue
        require(native["complete"] is True and native["sample_unchanged"] is None,
                "sampled or incomplete native inventory")
        objects = generation / arm / "objects"
        scope(objects)
        marker = regular(objects / "objects.json")
        manifest = json.loads(marker.read_text(encoding="utf-8"))
        rows = manifest["objects"]
        require(digest(marker) == native["manifest_sha256"][arm] and
                manifest["complete"] is True and manifest.get("backend", "llvm") == "llvm" and
                manifest["path_format"] == "manifest-relative-v1" and
                all(manifest.get(k) == v for k, v in native["target"].items()) and
                len(rows) == manifest["object_count"] == manifest["input_module_count"] == len(hashes) and
                {Path(row["input"]).name: row["ir_sha256"] for row in rows} == hashes and
                all(row["object"] == Path(row["input"]).stem + ".o" and
                    isinstance(row["size_bytes"], int) and row["size_bytes"] > 0 for row in rows) and
                sum(row["size_bytes"] for row in rows) == manifest["object_bytes"],
                f"object manifest differs: {objects}")
        yield objects, {row["object"]: row["sha256"] for row in rows}, {
            row["object"]: row["size_bytes"] for row in rows}


def compact_generation(generation, *, apply=False, planned=None):
    inventories = list(generation_inventories(generation))
    # Full preflight before changing even the first inventory.
    planned = set() if planned is None else planned
    estimates = [compact(folder, expected, sizes=sizes, planned=planned)
                 for folder, expected, sizes in inventories]
    if apply:
        estimates = [compact(folder, expected, apply=True, sizes=sizes)
                     for folder, expected, sizes in inventories]
    return {key: sum(row[key] for row in estimates) for key in ("local_bytes", "new_blob_bytes")}


def materialize_generation(generation, *, apply=False):
    inventories = list(generation_inventories(generation))
    for folder, expected, sizes in inventories:
        compact(folder, expected, sizes=sizes)
    count = 0
    for folder, expected, sizes in inventories:
        view = View(folder)
        if view.modules is None:
            continue
        for name, value in expected.items():
            dest = folder / name
            source = view.resolve(name, value)
            if present(dest):
                continue
            count += source.stat().st_size
            if apply:
                fd, temporary = tempfile.mkstemp(prefix=".restore-", dir=folder)
                temp = Path(temporary)
                try:
                    with os.fdopen(fd, "wb") as out, source.open("rb") as inp:
                        shutil.copyfileobj(inp, out, 1024 * 1024)
                    require(digest(temp) == value, f"restored module differs: {dest}")
                    os.replace(temp, dest)
                finally:
                    temp.unlink(missing_ok=True)
        if apply:
            require(all(digest(regular(folder / name)) == value for name, value in expected.items()),
                    "restored inventory incomplete")
            (folder / INDEX).unlink()
    return count
