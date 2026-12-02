"""Authenticate static VU1 program identities and build matched host runners."""
import hashlib
import json
from pathlib import Path
import os
import shutil
import subprocess


# PR #7 squash merge preserved the exact validated Git tree. Historic
# receipts keep their actual commit SHA; never rewrite an archive to the new pin.
VALIDATED_R5900_COMMITS = frozenset((
    "ec08080e13040aad5a8efc68024237551449e44c",
    "44eeb851100d987bcabbc1104440b863a2155814",
))
VALIDATED_R5900_TREE = "f321885cb1069d4e7dc15b1d07e3140746053a89"


def validate_r5900_source_identity(pin, tree, expected_pin):
    if (expected_pin not in VALIDATED_R5900_COMMITS or
            pin not in VALIDATED_R5900_COMMITS or tree != VALIDATED_R5900_TREE):
        raise ValueError("R5900 source does not match the validated optimisation tree")


def validated_r5900_source(source, expected_pin="ec08080e13040aad5a8efc68024237551449e44c"):
    prefix = ["git", "-C", str(source)]
    pin = subprocess.check_output([*prefix, "rev-parse", "HEAD"], text=True).strip()
    tree = subprocess.check_output([*prefix, "rev-parse", "HEAD^{tree}"], text=True).strip()
    validate_r5900_source_identity(pin, tree, expected_pin)
    subprocess.run([*prefix, "diff", "--quiet", "HEAD", "--"], check=True)
    return pin


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def receipt(path):
    path = path.resolve(strict=True)
    data = json.loads(path.read_bytes())
    if data.get("profile_mul_corrections"):
        raise ValueError("profiled VU1 inventory cannot be compared")
    names = [row["capture"] for row in data["programs"]]
    if not names or names != sorted(set(names)):
        raise ValueError("VU1 inventory must have unique sorted captures")
    for i, row in enumerate(data["programs"]):
        name = row["object"]
        if Path(name).name != name or name not in (f"program_{i}.obj", f"program_{i}.o"):
            raise ValueError("invalid VU1 object name")
        if (sha(path.parent / name) != row["object_sha256"] or
                sha(path.parent / "ir" / f"program_{i}.ll") != row["ir_sha256"]):
            raise ValueError("VU1 static IR/object differs: " + name)
    ext = Path(data["programs"][0]["object"]).suffix
    if sha(path.parent / ("table" + ext)) != data["table_sha256"]:
        raise ValueError("VU1 static table differs")
    # Legacy receipts predate these optional flags. Do not rewrite their bytes.
    data.setdefault("scalar_readiness", False)
    data.setdefault("register_pilots", 0)
    data.setdefault("profile_mul_corrections", False)
    return data


def verify_regenerated_control(control_path, rebuilt_path):
    from build_vu1_aot import table_object_identity
    control, rebuilt = receipt(control_path), receipt(rebuilt_path)
    if (control["register_pilots"] or rebuilt["register_pilots"] or
            rebuilt["matched_static_receipt_sha256"] != sha(control_path) or
            any(control[key] != rebuilt[key] for key in
                ("compiler", "compiler_flags", "scalar_readiness")) or
            rebuilt["interpreter_only"] or len(control["programs"]) != len(rebuilt["programs"])):
        raise ValueError("regenerated VU1 control provenance differs")
    for a, b in zip(control["programs"], rebuilt["programs"]):
        if any(a[key] != b[key] for key in
               ("capture", "capture_sha256", "entry_pc", "ir_sha256", "object")) or (
            table_object_identity(control_path.parent / a["object"]) !=
            table_object_identity(rebuilt_path.parent / b["object"])):
            raise ValueError("regenerated VU1 control differs: " + a["capture"])
    ext = Path(control["programs"][0]["object"]).suffix
    if table_object_identity(control_path.parent / ("table" + ext)) != table_object_identity(
            rebuilt_path.parent / ("table" + ext)):
        raise ValueError("regenerated VU1 registration table differs")
    return {"programs": len(control["programs"]),
            "original_sha256": sha(control_path), "regenerated_sha256": sha(rebuilt_path)}


def successor_link_hits(raw):
    import re
    hits = re.findall(rb"(?m)^EE successor link hits: (\d+)\r?$", raw)
    if len(hits) != 1 or int(hits[0]) == 0:
        raise ValueError("successor link arm did not exercise a cached edge")
    return int(hits[0])


class NoNativeChange(ValueError):
    """A valid candidate produced identical native objects."""


def inventory_sizes(path, data):
    """COFF executable-section bytes; no guessed ELF section sizes."""
    import struct
    total = executable = 0
    windows = True
    for row in data["programs"]:
        obj = path.parent / row["object"]
        raw = obj.read_bytes()
        total += len(raw)
        if obj.suffix.lower() != ".obj":
            windows = False
            continue
        # table_object_identity validates the same COFF header.
        from build_vu1_aot import table_object_identity
        table_object_identity(obj)
        sections = struct.unpack_from("<H", raw, 2)[0]
        for i in range(sections):
            offset = 20 + 40 * i
            size = struct.unpack_from("<I", raw, offset + 16)[0]
            flags = struct.unpack_from("<I", raw, offset + 36)[0]
            if flags & 0x20000000:
                executable += size
    return {"object_bytes": total, "executable_section_bytes": executable if windows else None}


def validate_pair(control_path, candidate_path):
    control, candidate = receipt(control_path), receipt(candidate_path)
    def identity(data):
        return [(r["capture"], r["capture_sha256"], r["entry_pc"]) for r in data["programs"]]
    if (control.get("register_pilots", 0) or candidate.get("register_pilots") not in range(1, 512) or
            candidate["matched_static_receipt_sha256"] != sha(control_path) or
            any(control[key] != candidate[key] for key in
                ("compiler", "compiler_flags", "scalar_readiness")) or
            identity(control) != identity(candidate) or candidate["interpreter_only"]):
        raise ValueError("VU1 static comparison inputs differ")
    from build_vu1_aot import table_object_identity
    ext = Path(control["programs"][0]["object"]).suffix
    if table_object_identity(control_path.parent / ("table" + ext)) != table_object_identity(
            candidate_path.parent / ("table" + ext)):
        raise ValueError("VU1 registration table code differs")
    changed_programs = [
        b["capture"] for a, b in zip(control["programs"], candidate["programs"])
        if table_object_identity(control_path.parent / a["object"]) !=
           table_object_identity(candidate_path.parent / b["object"])]
    changed = len(changed_programs)
    if not changed:
        raise NoNativeChange("VU1 register pilot produced no changed native object")
    return {"control_receipt_sha256": sha(control_path),
            "candidate_receipt_sha256": sha(candidate_path),
            "register_pilots": candidate["register_pilots"],
            "programs": len(control["programs"]), "changed_objects": changed,
            "changed_programs": changed_programs,
            "control_sizes": inventory_sizes(control_path, control),
            "candidate_sizes": inventory_sizes(candidate_path, candidate)}


def cmake_cache(path):
    values = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith(("//", "#")) or "=" not in line:
            continue
        key_type, value = line.split("=", 1)
        if ":" in key_type:
            key, kind = key_type.split(":", 1)
            values[key] = (kind, value)
    return values


def host_configuration(root, active_build, isolated):
    """Mirror a single-config Ninja Release host build, not its mutable cache."""
    cache = cmake_cache(active_build / "CMakeCache.txt")
    def value(key):
        return cache.get(key, ("", ""))[1]
    if (value("CMAKE_GENERATOR") != "Ninja" or
            value("CMAKE_BUILD_TYPE") != "Release" or
            value("EE_ENABLE_WEBGPU") not in ("ON", "TRUE", "1") or
            value("EE_ENABLE_RAYLIB_WINDOW") not in ("ON", "TRUE", "1")):
        raise ValueError("P5o host build requires existing Ninja Release native WebGPU/raylib configuration")
    if Path(value("CMAKE_HOME_DIRECTORY")).resolve() not in (root, root / "r5900"):
        raise ValueError("active CMake build belongs to another checkout")
    manifest = Path(value("EE_VU1_AOT_STATIC_MANIFEST"))
    if not manifest.is_absolute():
        manifest = active_build / manifest
    if not manifest.is_file():
        raise ValueError("active build has no static VU1 manifest")
    control = manifest.parent / "vu1-static-receipt.json"
    receipt(control)
    keys = {"CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER", "CMAKE_MAKE_PROGRAM",
            "CMAKE_TOOLCHAIN_FILE", "CMAKE_BUILD_TYPE", "CMAKE_MSVC_RUNTIME_LIBRARY",
            "Python3_EXECUTABLE", "EE_ENABLE_PROFILING_SYMBOLS",
            "EE_MSVC_WARNINGS_AS_ERRORS", "EE_CLANG_WARNINGS_AS_ERRORS",
            "EE_ENABLE_WEBGPU", "EE_ENABLE_RAYLIB_WINDOW", "EE_WEBGPU_ROOT"}
    keys.update(key for key in cache if key.startswith((
        "CMAKE_C_FLAGS", "CMAKE_CXX_FLAGS", "CMAKE_EXE_LINKER_FLAGS",
        "CMAKE_SHARED_LINKER_FLAGS", "CMAKE_MODULE_LINKER_FLAGS",
        "FETCHCONTENT_SOURCE_DIR_")) and not key.endswith("_INIT"))
    args = ["cmake", "-S", str(root / "r5900"), "-B", str(isolated), "-G", "Ninja"]
    options = {key: value(key) for key in sorted(keys) if value(key) and cache[key][0] not in ("INTERNAL", "STATIC")}
    options.update(FETCHCONTENT_SOURCE_DIR_MIPS_SHARED=str(root),
                   R5900_TESTS_DIR=str(root / "tests_r5900"),
                   R5900_TOOLS_DIR=str(root / "tools_r5900"),
                   R5900_WORKSPACE_DIR=str(root))
    if not options.get("FETCHCONTENT_SOURCE_DIR_RAYLIB"):
        deps = Path(value("FETCHCONTENT_BASE_DIR") or str(active_build / "_deps"))
        if (deps / "raylib-src" / "src").is_dir():
            options["FETCHCONTENT_SOURCE_DIR_RAYLIB"] = str(deps / "raylib-src")
    args.extend("-D" + key + "=" + val for key, val in options.items())
    return args, control


def save_runner(build, destination):
    executable = build / ("ee_game_runner.exe" if os.name == "nt" else "ee_game_runner")
    if not executable.is_file():
        raise ValueError("isolated host runner was not built")
    destination.mkdir()
    shutil.copy2(executable, destination / executable.name)
    for library in build.glob("*.dll"):
        shutil.copy2(library, destination / library.name)
    return destination / executable.name
