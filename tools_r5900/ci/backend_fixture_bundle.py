"""Same-run native LLVM fixture binary bundle; preserve modes and verify identity."""

import argparse
import io
import json
import os
from pathlib import Path
import shutil
import sys
import tarfile

from backend_fixture_cache import (BINARIES, RECEIPT, ROOT, SUFFIX, digest,
                                   file_inventory, git, identity, key, tool)


CLI = ROOT / "build-ps2-backend-llvm/ps2_backend" / ("ps2_backend_llvm_cli" + SUFFIX)
BRIDGE = ROOT / "build-ps2-backend-llvm/ee_orc" / (
    "ee_orc_native.dll" if sys.platform == "win32" else "libee_orc_native.so")
FILES = {path.relative_to(ROOT).as_posix(): path for path in (*BINARIES, RECEIPT, CLI, BRIDGE)}
MANIFEST = "backend-inputs.json"


def input_identity():
    return {
        "schema": "ps2-ci-backend-inputs-v1",
        "revision": git("rev-parse", "HEAD"),
        "fixture_key": key(identity()),
        "compiler_sha256": digest(tool("clang++.exe" if sys.platform == "win32" else "clang++-22")),
    }


def difference_paths(expected, actual, prefix=""):
    if isinstance(expected, dict) and isinstance(actual, dict):
        result = []
        for name in sorted(expected.keys() | actual.keys()):
            path = f"{prefix}.{name}" if prefix else name
            if name not in expected or name not in actual:
                result.append(path)
            else:
                result.extend(difference_paths(expected[name], actual[name], path))
        return result
    return [prefix] if expected != actual else []


def require_identity(expected, actual, label):
    differences = difference_paths(expected, actual)
    if differences:
        raise ValueError(f"{label} differs: {', '.join(differences)}")


def runner_record():
    current = identity()
    return {"revision": git("rev-parse", "HEAD"), "r5900": current["r5900"],
            "image": current["image"]}


def reuse_windows_bundle(producer, consumer):
    # A different image is a reason to build fresh, never to admit a bundle.
    # All other runner fields and the source revisions must still agree.
    for record in (producer, consumer):
        if (not isinstance(record, dict) or set(record) != {"revision", "r5900", "image"} or
                not isinstance(record["image"], dict) or
                set(record["image"]) != {"ImageOS", "ImageVersion", "RUNNER_ARCH", "RUNNER_OS"} or
                not all(isinstance(value, str) and value for value in record["image"].values()) or
                not all(isinstance(record[name], str) and record[name] for name in ("revision", "r5900")) or
                record["image"]["RUNNER_OS"] != "Windows"):
            raise ValueError("Invalid Windows fixture runner record")
    differences = difference_paths(consumer, producer)
    if differences == ["image.ImageVersion"]:
        return False
    require_identity(consumer, producer, "Fixture runner record")
    return True


def write_output(name, value):
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as stream:
        stream.write(f"{name}={value}\n")


def verify_fixture():
    current = identity()
    if RECEIPT.is_symlink() or not RECEIPT.is_file():
        raise ValueError("Missing fixture cache receipt")
    receipt = json.loads(RECEIPT.read_text(encoding="utf-8"))
    if receipt != {"identity": current, "key": key(current), "files": file_inventory()}:
        raise ValueError("Fixture cache identity or executable digest mismatch")


def inventory():
    result = {}
    for name, path in FILES.items():
        if path.is_symlink() or not path.is_file() or not path.stat().st_size:
            raise ValueError(f"Missing or invalid fixture input: {path}")
        result[name] = {"size": path.stat().st_size, "sha256": digest(path)}
    return result


def pack(archive):
    verify_fixture()
    expected = input_identity()
    files = inventory()
    data = (json.dumps({"identity": expected, "files": files},
                       sort_keys=True, indent=2) + "\n").encode("utf-8")
    with tarfile.open(archive, "w:gz", compresslevel=1) as output:
        for name, path in FILES.items():
            output.add(path, arcname=name, recursive=False)
        entry = tarfile.TarInfo(MANIFEST)
        entry.size = len(data)
        output.addfile(entry, io.BytesIO(data))
    if input_identity() != expected or inventory() != files:
        raise ValueError("Fixture inputs changed while packing")


def unpack(archive):
    with tarfile.open(archive, "r:gz") as source:
        members = source.getmembers()
        if (len(members) != len(FILES) + 1 or
                {member.name for member in members} != set(FILES) | {MANIFEST} or
                any(not member.isfile() for member in members)):
            raise ValueError("Unexpected fixture bundle members")
        manifest = source.getmember(MANIFEST)
        if manifest.size > 65536:
            raise ValueError("Fixture bundle manifest too large")
        data = json.load(source.extractfile(manifest))
        expected = input_identity()
        require_identity(expected, data["identity"], "Fixture bundle identity")
        if set(data["files"]) != set(FILES):
            raise ValueError("Fixture bundle file inventory differs")
        # Extract only the fixed, known file inventory, never arbitrary archive
        # paths or links. Preserve executability after artifact transfer.
        for name, path in FILES.items():
            member = source.getmember(name)
            if member.size != data["files"][name]["size"]:
                raise ValueError(f"Fixture bundle size differs: {name}")
            path.parent.mkdir(parents=True, exist_ok=True)
            if path.parent.resolve() != path.parent or path.is_symlink():
                raise ValueError(f"Redirected fixture bundle destination: {path}")
            with source.extractfile(member) as incoming, path.open("xb") as output:
                shutil.copyfileobj(incoming, output)
            if sys.platform != "win32":
                path.chmod(member.mode & 0o777)
    if inventory() != data["files"] or input_identity() != expected:
        raise ValueError("Fixture bundle digest or identity differs")
    verify_fixture()
    print(f"Verified native LLVM fixture inputs for {expected['revision']}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("pack", "unpack", "record-runner", "select-windows"))
    parser.add_argument("archive", type=Path, nargs="?")
    args = parser.parse_args()
    if args.command in ("pack", "unpack"):
        if args.archive is None:
            parser.error("archive is required")
        (pack if args.command == "pack" else unpack)(args.archive)
    elif args.archive is not None:
        parser.error("runner selection does not accept an archive")
    elif args.command == "record-runner":
        write_output("runner", json.dumps(runner_record(), separators=(",", ":")))
    else:
        producer = json.loads(os.environ["BACKEND_PRODUCER_RUNNER"])
        consumer = runner_record()
        reuse = reuse_windows_bundle(producer, consumer)
        print(f"Windows fixture producer image: {producer['image']['ImageVersion']}; "
              f"consumer image: {consumer['image']['ImageVersion']}; "
              f"{'restore exact bundle' if reuse else 'rebuild on current runner'}", flush=True)
        write_output("reuse", str(reuse).lower())


if __name__ == "__main__":
    main()
