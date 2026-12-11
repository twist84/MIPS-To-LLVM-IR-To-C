#!/usr/bin/env python3
"""Compile captured VU1 programs into opt-in native libraries.

Unsupported captures remain interpreter-only. Existing libraries are not
deleted; the runtime checks exact microcode bytes before every native entry.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import time


def instrument_mul_corrections(ir):
    counts = (
        "@vu_mul_profile_counts = internal global [3 x i64] zeroinitializer, align 8\n"
        "declare i4 @llvm.ctpop.i4(i4)\n")
    ir = ir.replace("define internal ", counts + "define internal ", 1)
    start = re.search(
        r"(?m)^define internal [^\n]* @vu_mul4\([^\n]*\) alwaysinline \{\nentry:\n",
        ir)
    if start is None:
        raise ValueError("generated VU1 IR is missing the expected vu_mul4 entry")
    call_counter = """  %vu_mul_profile_call_ptr = getelementptr inbounds [3 x i64], ptr @vu_mul_profile_counts, i64 0, i64 0
  %vu_mul_profile_call_old = load i64, ptr %vu_mul_profile_call_ptr, align 8
  %vu_mul_profile_call_new = add i64 %vu_mul_profile_call_old, 1
  store i64 %vu_mul_profile_call_new, ptr %vu_mul_profile_call_ptr, align 8
"""
    ir = ir[:start.end()] + call_counter + ir[start.end():]
    correct = re.search(r"(?m)^correct:\n", ir[start.start():])
    if correct is None:
        raise ValueError("generated VU1 IR is missing the vu_mul4 correction path")
    correct_offset = start.start() + correct.end()
    correction_counter = """  %vu_mul_profile_correct_ptr = getelementptr inbounds [3 x i64], ptr @vu_mul_profile_counts, i64 0, i64 1
  %vu_mul_profile_correct_old = load i64, ptr %vu_mul_profile_correct_ptr, align 8
  %vu_mul_profile_correct_new = add i64 %vu_mul_profile_correct_old, 1
  store i64 %vu_mul_profile_correct_new, ptr %vu_mul_profile_correct_ptr, align 8
  %vu_mul_profile_lane_count = call i4 @llvm.ctpop.i4(i4 %mask)
  %vu_mul_profile_lane_wide = zext i4 %vu_mul_profile_lane_count to i64
  %vu_mul_profile_lanes_ptr = getelementptr inbounds [3 x i64], ptr @vu_mul_profile_counts, i64 0, i64 2
  %vu_mul_profile_lanes_old = load i64, ptr %vu_mul_profile_lanes_ptr, align 8
  %vu_mul_profile_lanes_new = add i64 %vu_mul_profile_lanes_old, %vu_mul_profile_lane_wide
  store i64 %vu_mul_profile_lanes_new, ptr %vu_mul_profile_lanes_ptr, align 8
"""
    ir = ir[:correct_offset] + correction_counter + ir[correct_offset:]
    accessor = """
define dso_local dllexport void @ee_vu1_mul_profile(ptr %out) nounwind {
entry:
  %count_ptr = getelementptr inbounds [3 x i64], ptr @vu_mul_profile_counts, i64 0, i64 0
  %count = load i64, ptr %count_ptr, align 8
  store i64 %count, ptr %out, align 8
  %correction_ptr = getelementptr inbounds [3 x i64], ptr @vu_mul_profile_counts, i64 0, i64 1
  %corrections = load i64, ptr %correction_ptr, align 8
  %correction_out = getelementptr inbounds i64, ptr %out, i64 1
  store i64 %corrections, ptr %correction_out, align 8
  %lanes_ptr = getelementptr inbounds [3 x i64], ptr @vu_mul_profile_counts, i64 0, i64 2
  %lanes = load i64, ptr %lanes_ptr, align 8
  %lanes_out = getelementptr inbounds i64, ptr %out, i64 2
  store i64 %lanes, ptr %lanes_out, align 8
  ret void
}
"""
    info_export = re.search(r"(?m)^define dso_local dllexport ptr @ee_vu1_aot_info\(", ir)
    if info_export is None:
        ir += accessor
    else:
        ir = ir[:info_export.start()] + accessor + ir[info_export.start():]
    return ir


def build_library(clang, ir, library, opt, march):
    command = [clang, f"-O{opt}", "-shared", "-fuse-ld=lld",
               "-Wno-override-module", str(ir), "-o", str(library)]
    if march == "native":
        command.append("-march=native")
    if os.name == "nt":
        # Generated code can require __chkstk for register spills or other
        # large stack frames. Keep the Windows stack probes and link the
        # normal MSVC support libraries. /noentry still prevents CRT startup.
        command += ["-Wl,/noentry"]
    else:
        command += ["-fPIC"]
    subprocess.run(command, check=True)


PACKAGE_SYMBOLS = {
    "ee_vu1_aot_info": "ptr",
    "ee_vu1_aot_code": "ptr",
    "ee_vu1_program": "i32",
    "ee_vu1_mul_profile": "void",
}


def package_program(ir, index, profiled):
    names = [name for name in PACKAGE_SYMBOLS if name != "ee_vu1_mul_profile" or profiled]
    for name in names:
        ir, count = re.subn(r"@" + name + r"(?=\()", f"@{name}_{index}", ir)
        if count != 1:
            raise ValueError(f"expected one generated definition for {name}")
    ir = ir.replace("dso_local dllexport ", "dso_local hidden ")
    ir = re.sub(r"(?m)^@_fltused = [^\n]*\n", "", ir)
    if os.name != "nt":
        ir = re.sub(r"(?m)^define dso_local (?!hidden )", "define dso_local hidden ", ir)
    return ir


def table_ir(count, profiled, shared):
    lines = []
    rows = []
    for index in range(count):
        pointers = []
        for name, ret in PACKAGE_SYMBOLS.items():
            if name == "ee_vu1_mul_profile" and not profiled:
                pointers.append("ptr null")
                continue
            symbol = f"@{name}_{index}"
            # Only addresses are used here. The program ABI stays in the
            # generated object and the runtime's typed descriptor.
            lines.append(f"declare hidden {ret} {symbol}(...)")
            pointers.append(f"ptr {symbol}")
        rows.append("[4 x ptr] [" + ", ".join(pointers) + "]")
    lines += [
        f"@programs = private constant [{count} x [4 x ptr]] [",
        ",\n".join(rows),
        "]",
        f"@table = private constant {{i32, i32, ptr}} {{i32 1, i32 {count}, ptr @programs}}",
    ]
    if shared and os.name == "nt":
        lines.append("@_fltused = dso_local global i32 9875, align 4")
    linkage = " dllexport" if shared and os.name == "nt" else ""
    entry = "ee_vu1_aot_table_v1" if shared else "ee_vu1_aot_static_table_v1"
    lines.append(f"define dso_local{linkage} ptr @{entry}() {{ ret ptr @table }}")
    return "\n".join(lines) + "\n"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def table_object_identity(path):
    """Compare code/relocations/symbols, ignoring only standard COFF TimeDateStamp."""
    data = path.read_bytes()
    if path.suffix.lower() == ".obj":
        if len(data) < 20:
            raise ValueError("truncated COFF table object")
        machine, sections, _, symbols_at, symbols, optional, _ = struct.unpack_from(
            "<HHIIIHH", data)
        if (machine not in (0x14c, 0x8664, 0xaa64) or not sections or optional or
                20 + 40 * sections > len(data) or
                (symbols and (symbols_at < 20 + 40 * sections or
                              symbols_at + 18 * symbols > len(data)))):
            raise ValueError("unsupported COFF table object header")
        data = data[:4] + bytes(4) + data[8:]
    return hashlib.sha256(data).hexdigest()


def build_package_set(args, clang, recomp, captures, out, suffix):
    started = time.perf_counter()
    legacy = out / "individual"
    combined = out / "combined"
    static = out / "static"
    programs = out / "programs"
    for directory in (legacy, combined, static, programs):
        directory.mkdir(parents=True)
    flags = [f"-O{args.opt}", "-Wno-override-module"]
    if args.march == "native":
        flags.append("-march=native")
    if os.name != "nt":
        flags.append("-fPIC")
    shared_flags = ["-shared", "-fuse-ld=lld"]
    if os.name == "nt":
        shared_flags += ["-Wl,/noentry"]

    def compile_ir(ir, obj):
        subprocess.run([clang, *flags, "-c", str(ir), "-o", str(obj)], check=True)

    def link_shared(objects, library):
        # Keep large capture inventories within Windows command-line limits.
        response = library.with_suffix(".rsp")
        response.write_text("\n".join(f'"{path.as_posix()}"' for path in objects),
                            encoding="utf-8")
        subprocess.run([clang, *shared_flags, "@" + str(response),
                        "-o", str(library)], check=True)
        response.unlink()

    ext = ".obj" if os.name == "nt" else ".o"

    def build_one(item):
        index, capture = item
        capture_hash = digest(capture)
        start = int(capture.stem.split("-", 1)[0], 16)
        ir = programs / (capture.stem + ".ll")
        subprocess.run([str(recomp.resolve()), str(capture.resolve()), hex(start), str(ir)],
                       check=True)
        if digest(capture) != capture_hash:
            raise ValueError(f"capture changed during compilation: {capture.name}")
        source = ir.read_text(encoding="utf-8")
        if args.profile_mul_corrections:
            source = instrument_mul_corrections(source)
            ir.write_text(source, encoding="utf-8")
        distinct_ir = programs / f"program_{index}.ll"
        distinct_ir.write_text(package_program(source, index, args.profile_mul_corrections),
                               encoding="utf-8")
        obj = static / f"program_{index}{ext}"
        compile_ir(distinct_ir, obj)
        legacy_obj = programs / f"individual_{index}{ext}"
        compile_ir(ir, legacy_obj)
        library = legacy / (capture.stem + suffix)
        link_shared([legacy_obj], library)
        return obj, {
            "capture": capture.name, "capture_sha256": capture_hash, "entry_pc": start,
            "ir_sha256": digest(ir), "packaged_ir_sha256": digest(distinct_ir),
            "object_sha256": digest(obj), "individual_object_sha256": digest(legacy_obj),
            "individual_library_sha256": digest(library),
        }

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(build_one, enumerate(captures)))
    objects, inventory = zip(*results)
    for directory, shared in ((combined, True), (static, False)):
        ir = directory / "table.ll"
        ir.write_text(table_ir(len(inventory), args.profile_mul_corrections, shared),
                      encoding="utf-8")
        compile_ir(ir, directory / ("table" + ext))
    library = combined / ("vu1-aot" + suffix)
    link_shared([combined / ("table" + ext), *objects], library)
    manifest = static / "vu1-objects.cmake"
    object_lines = [f'    "${{CMAKE_CURRENT_LIST_DIR}}/{obj.name}"' for obj in objects]
    manifest.write_text("\n".join([
        "set(EE_VU1_AOT_OBJECTS", f'    "${{CMAKE_CURRENT_LIST_DIR}}/table{ext}"',
        *object_lines, ")", "",
    ]), encoding="utf-8")
    for directory in (legacy, combined):
        (directory / "vu1-build-target.txt").write_text(args.march + "\n", encoding="utf-8")
        (directory / "vu1-profile-mode.txt").write_text(
            ("mul-corrections" if args.profile_mul_corrections else "off") + "\n",
            encoding="utf-8")
    (out / "vu1-package-receipt.json").write_text(json.dumps({
        "compiler": subprocess.check_output([clang, "--version"], text=True),
        "compiler_flags": flags, "shared_linker_flags": shared_flags,
        "target": args.march, "programs": inventory,
        "combined_library_sha256": digest(library),
        "build_seconds": time.perf_counter() - started,
    }, indent=2) + "\n", encoding="utf-8")
    print(f"VU1 AOT packaging set: {len(inventory)} programs in {out}", flush=True)
    return 0


ARITHMETIC_POLICIES = {
    20: "strict-booth-v1",
    0x80000018: "full-significand-native-root-conversion-add-mac-v5",
    0x80000019: "native-direct-mul-v6",
    0x8000001A: "native-mixed-add-v7",
    0x8000001D: "native-estimate-x86-64-v8r1",
    0x8000001E: "native-efu-x86-64-v9r1",
}

def module_abi(source):
    matches = re.findall(r"(?m)^@vu1_metadata = private constant \[5 x i32\] \[i32 ([0-9]+),", source)
    if len(matches) != 1 or int(matches[0]) not in ARITHMETIC_POLICIES:
        raise ValueError("unsupported or duplicate VU1 module ABI")
    return int(matches[0])


def build_static(args, clang, recomp, captures, out):
    """Publish only the static inventory, keeping one IR and object per program."""
    out.parent.mkdir(parents=True, exist_ok=True)
    receipt_name = "vu1-static-receipt.json"
    if out.exists() and (out.is_symlink() or
                         (any(out.iterdir()) and not (out / receipt_name).is_file())):
        raise ValueError("refusing to replace a directory not owned by the static VU1 builder")
    converter = getattr(args, "llvm_to_c", None)
    if out.exists() and (out / receipt_name).is_file():
        old = json.loads((out / receipt_name).read_text(encoding="utf-8"))
        if old.get("backend", "llvm") != ("c23" if converter else "llvm"):
            raise ValueError("VU1 static backend changed; use a separate output directory")
    ext = ".obj" if os.name == "nt" else ".o"
    flags = [f"-O{args.opt}", "-Wno-override-module"]
    if args.march == "native":
        flags.append("-march=native")
    if os.name != "nt":
        flags.append("-fPIC")
    with tempfile.TemporaryDirectory(prefix=".vu1-static-", dir=out.parent) as temp:
        stage = Path(temp) / "static"
        stage.mkdir()
        ir_dir = stage / "ir"
        ir_dir.mkdir()
        c_dir = stage / "c"
        if converter:
            c_dir.mkdir()
        def build_one(item):
            index, capture = item
            capture_hash = digest(capture)
            start = int(capture.stem.split("-", 1)[0], 16)
            ir = ir_dir / f"program_{index}.ll"
            result = subprocess.run(
                [str(recomp.resolve()), str(capture.resolve()), hex(start), str(ir)] +
                (["--scalar-readiness"] if args.scalar_readiness else []) +
                ([f"--register-pilots={args.register_pilots}"] if args.register_pilots else []) +
                (["--cfg-admission"] if args.cfg_admission else []),
                capture_output=True, text=True)
            if result.returncode == 3:
                ir.unlink(missing_ok=True)
                return None
            result.check_returncode()
            if digest(capture) != capture_hash:
                raise ValueError(f"capture changed: {capture.name}")
            source = ir.read_text(encoding="utf-8")
            if args.profile_mul_corrections:
                source = instrument_mul_corrections(source)
            admission = None
            if args.cfg_admission:
                prefix = "VU1 CFG admission: "
                lines = [line[len(prefix):] for line in result.stderr.splitlines()
                         if line.startswith(prefix)]
                if len(lines) != 1:
                    raise ValueError("missing VU1 CFG admission: " + capture.name)
                admission = json.loads(lines[0])
                if admission.get("supported") is not True:
                    raise ValueError("invalid VU1 CFG admission: " + capture.name)
            return (index, capture.name, capture_hash, start, source, admission)
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            lifted = list(pool.map(build_one, enumerate(captures)))
        # Reindex supported captures densely so the static table has no holes.
        for path in ir_dir.glob("*.ll"):
            path.unlink()
        supported = [row for row in lifted if row is not None]
        if not supported:
            raise ValueError("no supported VU1 captures")
        abis = {module_abi(row[4]) for row in supported}
        if len(abis) != 1:
            raise ValueError("mixed VU1 arithmetic policies")
        abi = abis.pop()
        policy = ARITHMETIC_POLICIES[abi]
        if args.match_static_receipt is not None:
            previous = json.loads(args.match_static_receipt.read_text(encoding="utf-8"))
            if (previous.get("vu1_aot_abi", 20) != abi or
                    previous.get("arithmetic_policy", "strict-booth-v1") != policy):
                raise ValueError("matched VU1 arithmetic policy changed")
        if args.match_static_receipt is not None and len(supported) != len(captures):
            raise ValueError("matched static inventory lost a supported program")
        def emit_one(item):
            index, (_, capture, capture_hash, start, source, admission) = item
            ir = ir_dir / f"program_{index}.ll"
            ir.write_text(package_program(source, index, args.profile_mul_corrections),
                          encoding="utf-8")
            obj = stage / f"program_{index}{ext}"
            compile_source = ir
            compile_flags = flags
            row = {}
            if converter:
                compile_source = c_dir / f"program_{index}.c"
                subprocess.run([str(converter), str(ir), str(compile_source)], check=True)
                compile_flags = [*flags, "-std=c23"]
                if os.name == "nt":
                    compile_flags += ["-fms-runtime-lib=dll"]
                row["c_sha256"] = digest(compile_source)
            subprocess.run([clang, *compile_flags, "-c", str(compile_source), "-o", str(obj)], check=True)
            return {"capture": capture, "capture_sha256": capture_hash, "entry_pc": start,
                    "ir_sha256": digest(ir), "object": obj.name, "object_sha256": digest(obj),
                    "q_sync_sites": source.count("call void @vu_q_sync("),
                    "p_sync_sites": source.count("call void @vu_scalar_sync("),
                    **({"cfg_admission": admission} if admission is not None else {}), **row}
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            inventory = list(pool.map(emit_one, enumerate(supported)))
        table = ir_dir / "table.ll"
        table.write_text(table_ir(len(inventory), args.profile_mul_corrections, False), encoding="utf-8")
        subprocess.run([clang, *flags, "-c", str(table), "-o", str(stage / ("table" + ext))], check=True)
        names = ["table" + ext, *[row["object"] for row in inventory]]
        (stage / "vu1-objects.cmake").write_text(
            "set(EE_VU1_AOT_OBJECTS\n" +
            "\n".join('    "${CMAKE_CURRENT_LIST_DIR}/' + name + '"' for name in names) +
            "\n)\n", encoding="utf-8")
        (stage / receipt_name).write_text(json.dumps({
            "compiler": subprocess.check_output([clang, "--version"], text=True),
            "compiler_flags": flags, "recompiler_sha256": digest(recomp),
            "vu1_aot_abi": abi, "arithmetic_policy": policy,
            "scalar_readiness": args.scalar_readiness,
            "register_pilots": args.register_pilots,
            "profile_mul_corrections": args.profile_mul_corrections,
            "matched_static_receipt_sha256": digest(args.match_static_receipt) if args.match_static_receipt else None,
            "backend": "c23" if converter else "llvm",
            "converter_sha256": digest(converter) if converter else None,
            "program_compiler_flags": ([*flags, "-std=c23",
                                       *(["-fms-runtime-lib=dll"] if os.name == "nt" else [])]
                                       if converter else flags),
            "table_backend": "llvm",
            "programs": inventory, "table_sha256": digest(stage / ("table" + ext)),
            "interpreter_only": [capture.name for capture, row in zip(captures, lifted) if row is None],
        }, indent=2) + "\n", encoding="utf-8")
        previous = Path(temp) / "previous"
        if converter and (out.exists() or out.is_symlink()):
            raise ValueError("C23 static destination appeared during build")
        if out.exists():
            out.rename(previous)
        try:
            stage.rename(out)
        except BaseException:
            if previous.exists():
                previous.rename(out)
            raise
    print(f"VU1 static AOT: {len(inventory)}/{len(captures)} captures compiled in {out}")
    return 0


def matching_static_captures(capture_dir, receipt_path):
    receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
    rows = receipt["programs"]
    names = [row["capture"] for row in rows]
    if not names or names != sorted(set(names)):
        raise ValueError("static receipt must contain unique sorted captures")
    captures = []
    for row in rows:
        name = row["capture"]
        if Path(name).name != name or not name.endswith(".bin"):
            raise ValueError("invalid static capture name")
        path = capture_dir / name
        if (not path.is_file() or digest(path) != row["capture_sha256"] or
                int(path.stem.split("-", 1)[0], 16) != row["entry_pc"]):
            raise ValueError("static receipt capture differs: " + name)
        captures.append(path)
    return captures


def matching_captures(capture_dir, baseline, suffix, march):
    target = (baseline / "vu1-build-target.txt").read_text(encoding="utf-8").strip()
    if target != march:
        raise ValueError(f"baseline target {target!r} differs from requested target {march!r}")
    names = sorted(path.stem for path in baseline.glob("*" + suffix))
    if not names:
        raise ValueError("baseline VU1 library inventory is empty")
    captures = [capture_dir / (name + ".bin") for name in names]
    missing = [path.name for path in captures if not path.is_file()]
    if missing:
        raise ValueError(f"missing baseline capture files: {missing}")
    return captures


def main():
    from r5900_layout import default_game_directory
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--elf", type=Path, help="Select the game ELF; defaults to PS2_GAME BOOT2")
    parser.add_argument("--capture", type=Path)
    parser.add_argument("--out", type=Path, help="Explicit output for experimental packaging")
    parser.add_argument("--static-only", action="store_true", help="Build only the static inventory")
    parser.add_argument("--scalar-readiness", action="store_true",
                        help="experimental Q/P readiness IR analysis; requires matched static inventory")
    parser.add_argument("--register-pilots", type=int, choices=range(512), default=0,
                        help="matched static IR mask: VF/ACC=1, VI=2, readiness=4, fixed stall=8, MAC=16, STATUS=32, zero MUL=64, state-set=128, MAC liveness=256")
    parser.add_argument("--cfg-admission", action="store_true", help="archive generator CFG admission diagnostics")
    parser.add_argument("--match-static-receipt", type=Path,
                        help="build exactly the supported captures authenticated by a static receipt")
    parser.add_argument("--llvm-to-c", type=Path,
                        help="Opt-in C23 static program objects; requires explicit fresh --out")
    parser.add_argument("--clang", help="Explicit Clang executable")
    parser.add_argument("--opt", choices=("0", "1", "2", "3"), default="3")
    parser.add_argument("--march", choices=("generic", "native"), default="generic",
                        help="native tunes for this host only; use a separate output directory")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--match-inventory", type=Path,
                        help="rebuild exactly the captures represented in the baseline library directory; requires fresh output")
    parser.add_argument("--profile-mul-corrections", action="store_true",
                        help="instrument vector FMAC multiply and exact-correction counts in this separate diagnostic inventory")
    parser.add_argument("--native-mul", action="store_true",
                        help="experimental vector host multiplication; fresh explicit individual library output only")
    parser.add_argument("--native-add", action="store_true",
                        help="also use native SIMD ADD/SUB; requires --native-mul")
    parser.add_argument("--shortcut-profile", action="store_true",
                        help="instrument actual host multiply/fallback calls (diagnostic only)")
    parser.add_argument("--package-set", action="store_true",
                        help="build matched individual, static and combined configurations")
    args = parser.parse_args()
    if args.native_add and not args.native_mul:
        parser.error("--native-add requires --native-mul")
    if args.shortcut_profile and not args.native_mul:
        parser.error("--shortcut-profile requires --native-mul")
    if args.native_mul:
        if (args.out is None or args.capture is None or args.out.exists() or args.out.is_symlink() or
                args.static_only or args.package_set or args.match_inventory or args.match_static_receipt or
                args.profile_mul_corrections or args.llvm_to_c or args.register_pilots or args.scalar_readiness):
            parser.error("--native-mul requires explicit capture and fresh individual library output")
        output, capture = args.out.resolve(), args.capture.resolve()
        if output == capture or capture in output.parents or output in capture.parents:
            parser.error("shortcut output must be separate from capture directory")
    if args.cfg_admission and args.match_static_receipt is None:
        parser.error("--cfg-admission requires --match-static-receipt")
    if args.register_pilots and args.match_static_receipt is None:
        parser.error("--register-pilots requires --match-static-receipt")
    if args.scalar_readiness and args.match_static_receipt is None:
        parser.error("--scalar-readiness requires --match-static-receipt")
    if args.match_static_receipt is not None and (
            not args.static_only or args.out is None or args.match_inventory is not None or
            args.package_set or args.profile_mul_corrections):
        parser.error("--match-static-receipt requires --static-only and fresh explicit --out")
    suffix = ".dll" if os.name == "nt" else ".so"
    executable = "vu1_recomp.exe" if os.name == "nt" else "vu1_recomp"
    recomp = args.build_dir / executable
    if not recomp.is_file():
        recomp = args.build_dir / "Release" / executable
    clang = shutil.which(args.clang or "clang")
    if clang is None and os.name == "nt" and not args.clang:
        candidate = Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "LLVM/bin/clang.exe"
        if candidate.is_file():
            clang = str(candidate)
    if clang is None or not recomp.is_file():
        parser.error("clang and the built vu1_recomp executable are required")
    if args.llvm_to_c is not None:
        args.llvm_to_c = args.llvm_to_c.resolve()
        if not args.llvm_to_c.is_file():
            parser.error("--llvm-to-c executable does not exist")
        if not args.static_only or args.out is None or args.capture is None:
            parser.error("--llvm-to-c requires --static-only, explicit --capture and fresh --out")
        if args.package_set or args.match_inventory or args.profile_mul_corrections:
            parser.error("--llvm-to-c does not support comparison or profiling modes yet")
        # A fresh isolated output prevents stale objects or accidentally
        # replacing captures, source trees or the default native inventory.
        output = args.out.resolve()
        capture = args.capture.resolve()
        if args.out.is_symlink() or output.exists():
            parser.error("--llvm-to-c requires a fresh output directory")
        if output == capture or capture in output.parents or output in capture.parents:
            parser.error("--llvm-to-c output must be separate from capture directory")
    if args.capture is None or args.out is None:
        try:
            vu1 = default_game_directory(args.elf, claim=True) / "vu1"
        except (OSError, ValueError) as error:
            parser.error(str(error))
        args.capture = args.capture or vu1 / "capture"
    if args.out is None:
        if args.package_set or args.match_inventory:
            parser.error("comparison modes require explicit --out")
        args.out = vu1 / "static"
        args.static_only = True
    if args.static_only and args.package_set:
        parser.error("--static-only and --package-set are mutually exclusive")
    out = args.out.resolve()
    if args.match_static_receipt is not None:
        if out.exists() or args.match_static_receipt.resolve().is_relative_to(out):
            parser.error("--match-static-receipt requires a fresh output directory")
        try:
            captures = matching_static_captures(args.capture, args.match_static_receipt)
        except (KeyError, OSError, ValueError) as error:
            parser.error(str(error))
        print(f"Matched static VU1 inventory: {len(captures)} captures", flush=True)
    elif args.match_inventory is not None:
        baseline = args.match_inventory.resolve()
        if out == baseline or (out.exists() and any(out.iterdir())):
            parser.error("--match-inventory requires a fresh output directory")
        try:
            captures = matching_captures(args.capture, baseline, suffix, args.march)
        except (OSError, ValueError) as error:
            parser.error(str(error))
        print(f"Matched baseline VU1 inventory: {len(captures)} captures", flush=True)
    else:
        captures = sorted(args.capture.glob("*.bin"))
    if not captures:
        parser.error("no captured VU1 programs")
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.static_only:
        try:
            if args.register_pilots:
                from vu1_register_pilot import receipt
                control = receipt(args.match_static_receipt)
                flags = [f"-O{args.opt}", "-Wno-override-module"]
                if args.march == "native":
                    flags.append("-march=native")
                if os.name != "nt":
                    flags.append("-fPIC")
                if (control.get("register_pilots", 0) or control.get("profile_mul_corrections") or
                        control["compiler_flags"] != flags or
                        control["compiler"] != subprocess.check_output([clang, "--version"], text=True) or
                        control["scalar_readiness"] != args.scalar_readiness):
                    raise ValueError("VU1 register pilot compiler or control flags differ")
            return build_static(args, clang, recomp, captures, out)
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            parser.error(str(error))
    if args.package_set:
        if args.match_inventory is None:
            parser.error("--package-set requires --match-inventory")
        try:
            return build_package_set(args, clang, recomp, captures, out, suffix)
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            parser.error(str(error))
    out.mkdir(parents=True, exist_ok=True)

    # A target-specific library can execute unsupported instructions on a
    # different host. Never mix portable and tuned libraries in one set.
    target_marker = out / "vu1-build-target.txt"
    if target_marker.exists():
        if target_marker.read_text(encoding="utf-8").strip() != args.march:
            parser.error("VU1 target changed; use a separate output directory")
    elif args.march == "native" and any(out.glob("*" + suffix)):
        parser.error("unidentified existing libraries; use a fresh native output directory")
    target_marker.write_text(args.march + "\n", encoding="utf-8")
    profile_marker = out / "vu1-profile-mode.txt"
    profile_mode = "mul-corrections" if args.profile_mul_corrections else "off"
    if (args.profile_mul_corrections and not profile_marker.exists() and
            any(out.glob("*" + suffix))):
        parser.error("profiled VU1 libraries require a fresh output directory")
    if profile_marker.exists() and profile_marker.read_text(encoding="utf-8").strip() != profile_mode:
        parser.error("VU1 profile mode changed; use a separate output directory")
    profile_marker.write_text(profile_mode + "\n", encoding="utf-8")
    shortcut_marker = out / "vu1-shortcut-mode.txt"
    shortcut_mode = "native-mul-add" if args.native_add else "native-mul" if args.native_mul else "exact"
    if args.shortcut_profile:
        shortcut_mode += "-profiled"
    if shortcut_marker.exists() and shortcut_marker.read_text(encoding="utf-8").strip() != shortcut_mode:
        parser.error("VU1 shortcut mode changed; use a separate output directory")
    shortcut_marker.write_text(shortcut_mode + "\n", encoding="utf-8")
    if args.native_mul:
        (out / "ir").mkdir()
    print(f"VU1 AOT target: {args.march}; arithmetic: {shortcut_mode}", flush=True)

    def build_one(capture):
        start = int(capture.stem.split("-", 1)[0], 16)
        with tempfile.TemporaryDirectory(prefix="vu1-", dir=out) as directory:
            ir = Path(directory) / "program.ll"
            result = subprocess.run([str(recomp.resolve()), str(capture.resolve()),
                                     hex(start), str(ir)],
                                    capture_output=True, text=True)
            if result.returncode == 3:
                return False
            result.check_returncode()
            if args.profile_mul_corrections:
                ir.write_text(instrument_mul_corrections(ir.read_text(encoding="utf-8")),
                              encoding="utf-8")
            if args.native_mul:
                from vu1_shortcut import transform
                source = transform(ir.read_text(encoding="utf-8"), args.shortcut_profile)
                if args.native_add:
                    from vu1_native_add import transform as add
                    source = add(source, args.shortcut_profile)
                ir.write_text(source, encoding="utf-8")
                shutil.copyfile(ir, out / "ir" / (capture.stem + ".ll"))
            library = Path(directory) / ("program" + suffix)
            build_library(clang, ir, library, args.opt, args.march)
            library.replace(out / (capture.stem + suffix))
            return True

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(build_one, captures))
    print(f"VU1 AOT: {sum(results)}/{len(results)} captures compiled; "
          f"{len(results) - sum(results)} interpreter-only")
    if args.native_mul:
        (out / "vu1-shortcut-receipt.json").write_text(json.dumps({
            "policy": shortcut_mode, "compiler": subprocess.check_output([clang, "--version"], text=True),
            "compiler_sha256": digest(Path(clang)), "march": args.march, "opt": args.opt,
            "recompiler_sha256": digest(recomp),
            "programs": [{"capture": capture.name, "capture_sha256": digest(capture),
                          "ir_sha256": digest(out / "ir" / (capture.stem + ".ll")),
                          "library_sha256": digest(out / (capture.stem + suffix))}
                         for capture, ok in zip(captures, results) if ok],
            "interpreter_only": [capture.name for capture, ok in zip(captures, results) if not ok],
        }, indent=2) + "\n", encoding="utf-8")
    if args.match_inventory is not None and not all(results):
        missing = [capture.name for capture, ok in zip(captures, results) if not ok]
        parser.error(f"baseline captures no longer compile: {missing}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
