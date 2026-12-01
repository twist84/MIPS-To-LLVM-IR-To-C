"""Isolated profile-selected EE IR PGO: same Clang baseline/use pipeline.

The production O5 cache is read-only. No substitution of native code
for guest state, no change to the function metadata or dispatch ABI.
"""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import zipfile

from link_native_objects import load_inputs, select_native_link_compiler
from replay_ee_dedup_experiment import sha


def run_logged(command, log, env):
    with log.open("wb") as stream:
        subprocess.run(list(map(str, command)), env=env, stdout=stream,
                       stderr=subprocess.STDOUT, check=True)


def stage_identity(raw, name):
    # IR PGO names local-linkage functions using the source identity.
    # Use exactly the same distinct basename in every compilation mode.
    if not re.fullmatch(r"[A-Za-z0-9_.]+\.ll", name):
        raise ValueError("invalid module basename")
    marker = ('source_filename = "' + name + '"\n').encode("ascii")
    pattern = rb'(?m)^source_filename = "[^"\r\n]*"\r?\n'
    found = re.findall(pattern, raw)
    if len(found) > 1:
        raise ValueError("duplicate source_filename")
    return re.sub(pattern, marker, raw) if found else marker + raw


class GuestPgo:
    def __init__(self, a, env, prior, library):
        if os.name != "nt":
            raise ValueError("guest IR PGO pilot requires Windows COFF")
        self.root = a.out / "guest-ir-pgo"
        self.root.mkdir()
        self.env = dict(env)
        self.env.pop("LLVM_PROFILE_FILE", None)
        self.jobs = a.jobs
        self.library_name = library.name
        self.original = a.profile / "objects"
        self.metadata_path = a.profile / "ir" / "ee_functions.json"
        self.meta, self.manifest, functions, objects = load_inputs(self.metadata_path, self.original)
        self.cache = json.loads((a.profile / "translation-cache.json").read_bytes())
        if (self.manifest.get("experimental_mixed_pipeline") or
                self.manifest.get("optimization_level") != 5 or
                self.manifest["native_target"] != self.cache["native_target"] or
                self.cache["metadata_sha256"] != sha(self.metadata_path)):
            raise ValueError("production O5 object inventory required")
        self.source_hashes = {}
        self.records = {Path(row["input"]).name: row for row in self.manifest["objects"]}
        self.paths = {Path(fn["ir_path"]).name: path for fn, path in zip(functions, objects)}
        self.symbols = {Path(fn["ir_path"]).name: fn["host_symbol"] for fn in functions}
        self.cxx = Path(select_native_link_compiler()).resolve()
        self.clang = self.cxx.with_name("clang.exe")
        self.profdata = self.cxx.with_name("llvm-profdata.exe")
        self.nm = self.cxx.with_name("llvm-nm.exe")
        tools = {"clang": self.clang, "clang++": self.cxx,
                 "llvm-profdata": self.profdata, "llvm-nm": self.nm}
        versions = {name: subprocess.check_output([str(tool), "--version"],
                    env=self.env, stderr=subprocess.STDOUT).decode("utf-8", errors="replace")
                    for name, tool in tools.items()}
        numbers = [re.search(r"(?i)\bversion\s+(\d+\.\d+\.\d+)", value)
                   for value in versions.values()]
        if not all(numbers) or len({match[1] for match in numbers}) != 1:
            raise ValueError("guest PGO tools must be from the same LLVM release")
        if versions["clang"].lower().find("windows") < 0:
            raise ValueError("Windows Clang toolchain required")
        self.flags = ["-target", self.manifest["target_triple"],
                      "-march=" + self.manifest["native_target"]["cpu"],
                      "-O2", "-Werror=profile-instr-out-of-date"]
        self.selected = {}
        self.public_symbols = {}
        source_dir = self.root / "ir"
        source_dir.mkdir()
        with zipfile.ZipFile(a.guest_pgo_capture) as outer:
            capture = json.loads(outer.read("gameplay-throughput.json"))
            if (capture["error"] is not None or not capture["attribution_only"] or
                    len(capture["runs"]) != 1):
                raise ValueError("completed P10 capture required")
            for key in ("elf", "ee_library", "recording", "memcard", "translation_cache", "ee_metadata"):
                if capture["inputs"][key] != prior["inputs"][key]:
                    raise ValueError("P10/P19 input differs: " + key)
            if (capture["pad_script"] != prior["pad_script"] or
                    capture["reference_rtc"] != prior["reference_rtc"]):
                raise ValueError("P10/P19 replay input differs")
            selection_file = self.root / "selection.zip"
            selection_file.write_bytes(outer.read("ee-hot-ir.zip"))
        with zipfile.ZipFile(selection_file) as archive:
            selection = json.loads(archive.read("selection.json"))
            if (selection != capture["ee_hot_ir"]["selection"] or
                    archive.read("ee_functions.json") != self.metadata_path.read_bytes() or
                    selection["metadata_sha256"] != sha(self.metadata_path) or
                    len(selection["modules"]) != 29):
                raise ValueError("expected authenticated 29-module P10 selection")
            for name, digest in selection["modules"].items():
                raw = archive.read("ir/" + name)
                path = a.profile / "ir" / name
                if (hashlib.sha256(raw).hexdigest() != digest or sha(path) != digest or
                        self.records[name]["ir_sha256"] != digest or
                        self.cache["ir_hashes"][name] != digest):
                    raise ValueError("captured source differs: " + name)
                # The production manifest includes internal definitions that
                # can legally disappear through inlining. Compare only actual
                # external LLVM definitions, not that pre-codegen inventory.
                import llvmlite.binding as llvm
                with llvm.create_context() as context, llvm.parse_assembly(
                        raw.decode("utf-8"), context=context) as module:
                    module.verify()
                    public = sorted(fn.name for fn in module.functions
                                    if not fn.is_declaration and fn.linkage == llvm.Linkage.external)
                if self.symbols[name] not in public:
                    raise ValueError("selected guest entry is not externally defined: " + name)
                self.public_symbols[name] = public
                staged = source_dir / name
                staged.write_bytes(stage_identity(raw, name))
                self.selected[name] = staged
                self.source_hashes[str(path)] = digest
        self.receipt = {"production_cache_compatible": False, "source_sha256": self.source_hashes,
                        "staged_ir_sha256": {name: sha(path) for name, path in self.selected.items()},
                        "compiler_flags": self.flags, "tool_versions": versions,
                        "original_native_target": self.manifest["native_target"],
                        "selection_sha256": sha(selection_file), "builds": {}}
        self.save_receipt()

    def save_receipt(self):
        (self.root / "receipt.json").write_text(json.dumps(self.receipt, indent=2) + "\n",
                                               encoding="utf-8")

    def preflight(self):
        """Exercise a DLL with an IR PGO runtime and normal process exit."""
        path = self.root / "preflight"
        path.mkdir()
        source = path / "probe.ll"
        source.write_text('''source_filename = "ee_pgo_probe.ll"
define dllexport i32 @guest_probe(i32 %x) {
entry:
  %test = icmp eq i32 %x, 0
  br i1 %test, label %hot, label %cold
hot:
  %a = call i32 @hot_target(i32 %x)
  ret i32 %a
cold:
  %b = call i32 @cold_target(i32 %x)
  ret i32 %b
}
declare i32 @hot_target(i32)
declare i32 @cold_target(i32)
''', encoding="ascii")
        helper = path / "targets.c"
        helper.write_text("int hot_target(int x) { return x + 1; }\n"
                          "int cold_target(int x) { return x + 2; }\n", encoding="ascii")
        training = path / "probe-training.dll"
        obj = path / "probe-training.o"
        run_logged([self.clang, *self.flags, "-fprofile-generate", "-fprofile-update=atomic",
                    "-c", source, "-o", obj], path / "compile.log", self.env)
        run_logged([self.clang, "-shared", "-fprofile-generate", obj, helper,
                    "-o", training], path / "link.log", self.env)
        # Test normal exit of a process holding a DLL, like the retail runner.
        # No Python-side profiling runtime and no instrumentation in the loader.
        raw = path / "probe.profraw"
        merged = path / "probe.profdata"
        loader = ("import ctypes,sys; d=ctypes.CDLL(sys.argv[1]); "
                  "f=d.guest_probe; f.argtypes=[ctypes.c_int]; f.restype=ctypes.c_int; "
                  "assert all(f(0)==1 for _ in range(90)); "
                  "assert all(f(1)==3 for _ in range(10))")
        run_logged([sys.executable, "-c", loader, training], path / "train.log",
                   dict(self.env, LLVM_PROFILE_FILE=str(raw)))
        self.merge(raw, merged, path / "merge.log")
        counts = self.counts(merged, path / "counts.log")
        if b"guest_probe:" not in counts:
            raise ValueError("DLL preflight did not record guest function")
        optimized = path / "probe-use.ll"
        run_logged([self.clang, *self.flags, "-fprofile-use=" + str(merged),
                    "-S", "-emit-llvm", source, "-o", optimized],
                   path / "use.log", self.env)
        if not re.search(rb'!\{!"branch_weights", i32 90, i32 10\}', optimized.read_bytes()):
            raise ValueError("DLL preflight did not recover measured branch weights")
        # Also exercise explicit DLL unload: the real runner may release the
        # game DLL before process exit. Both lifetime patterns must work.
        unload_raw = path / "probe-unload.profraw"
        unload_profile = path / "probe-unload.profdata"
        run_logged([sys.executable, "-c", loader + "; import _ctypes; _ctypes.FreeLibrary(d._handle)", training],
                   path / "unload.log", dict(self.env, LLVM_PROFILE_FILE=str(unload_raw)))
        self.merge(unload_raw, unload_profile, path / "merge-unload.log")
        unload_counts = self.counts(unload_profile, path / "counts-unload.log")
        if b"guest_probe:" not in unload_counts:
            raise ValueError("DLL unload did not record guest function")
        self.receipt["preflight"] = {"raw_sha256": sha(raw), "merged_sha256": sha(merged),
                                     "unload_raw_sha256": sha(unload_raw),
                                     "unload_merged_sha256": sha(unload_profile),
                                     "branch_weights": [90, 10]}
        self.save_receipt()

    def merge(self, raw, merged, log):
        if not raw.is_file() or not raw.stat().st_size:
            raise ValueError("instrumented DLL did not write profile at process exit")
        run_logged([self.profdata, "merge", "-o", merged, raw], log, self.env)

    def counts(self, profile, log):
        raw = subprocess.check_output([str(self.profdata), "show", "--all-functions",
                                       "--counts", str(profile)], env=self.env,
                                      stderr=subprocess.STDOUT)
        log.write_bytes(raw)
        if not re.search(rb"Instrumentation level: IR\b", raw):
            raise ValueError("expected IR-level instrumentation profile")
        return raw

    def build(self, mode, profile=None):
        directory = self.root / mode
        directory.mkdir()
        obj_dir = directory / "objects"
        obj_dir.mkdir()
        flags = list(self.flags)
        if mode == "generate":
            flags += ["-fprofile-generate", "-fprofile-update=atomic"]
        elif mode == "use":
            flags += ["-fprofile-use=" + str(profile), "-Werror=profile-instr-unprofiled"]
        elif mode != "control":
            raise ValueError("invalid guest PGO build mode")

        def compile_one(item):
            name, source = item
            obj = obj_dir / (name + ".o")
            run_logged([self.clang, *flags, "-c", source, "-o", obj],
                       directory / (name + ".log"), self.env)
            symbols = subprocess.check_output([str(self.nm), "--defined-only", "--extern-only",
                                               str(obj)], env=self.env, stderr=subprocess.STDOUT)
            defined = {line.split()[-1].decode("ascii") for line in symbols.splitlines()
                       if line.strip()}
            record = self.records[name]
            if not set(self.public_symbols[name]).issubset(defined):
                raise ValueError("external guest definition inventory changed: " + name)
            return name, dict(record, object=obj.name, sha256=sha(obj),
                              defined_symbols=self.public_symbols[name],
                              size_bytes=obj.stat().st_size, experimental_ir_pgo=mode)

        with concurrent.futures.ThreadPoolExecutor(max_workers=self.jobs) as pool:
            replacements = dict(pool.map(compile_one, sorted(self.selected.items())))
        entries = [replacements.get(name, dict(record, object=str(self.paths[name])))
                   for name, record in self.records.items()]
        overlay = dict(self.manifest, objects=entries, production_cache_compatible=False,
                       experimental_mixed_pipeline="clang-ir-pgo-" + mode,
                       object_bytes=sum(row["size_bytes"] for row in entries))
        (obj_dir / "objects.json").write_text(json.dumps(overlay, indent=2) + "\n",
                                             encoding="utf-8")
        meta = directory / "ee_functions.json"
        meta.write_bytes(self.metadata_path.read_bytes())
        library = directory / self.library_name
        command = [sys.executable, Path(__file__).with_name("link_native_objects.py"),
                   meta, obj_dir, library, "--cxx", self.cxx,
                   "--cache-base", self.root / "common-cache.dll"]
        if mode == "generate":
            command += ["--guest-ir-pgo-training"]
        run_logged(command, directory / "link.log", self.env)
        link = json.loads(library.with_suffix(library.suffix + ".link.json").read_bytes())
        if (link["function_count"] != len(self.paths) or link["object_count"] != len(self.paths)
                or link["library_sha256"] != sha(library)):
            raise ValueError("guest PGO link inventory differs")
        self.receipt["builds"][mode] = {
            "flags": flags, "library_sha256": sha(library),
            "library_bytes": library.stat().st_size,
            "selected_objects": replacements, "unchanged_objects": len(entries) - len(replacements)}
        self.save_receipt()
        return library

    def finish_profile(self, raw):
        merged = self.root / "gameplay.profdata"
        self.merge(raw, merged, self.root / "merge.log")
        counts = self.counts(merged, self.root / "counts.log")
        for name in self.selected:
            symbol = self.symbols[name].encode("ascii")
            match = re.search(rb"(?m)^  " + re.escape(symbol) + rb":\s*\r?\n"
                              rb"(?:^    [^\r\n]*\r?\n)*?^    Block counts: \[([^\]]*)\]", counts)
            if not match or not any(int(value) > 0 for value in re.findall(rb"\d+", match[1])):
                raise ValueError("missing or unexercised selected guest profile: " + name)
        self.receipt["training_profile"] = {"raw_sha256": sha(raw), "merged_sha256": sha(merged)}
        self.save_receipt()
        return merged

    def verify(self):
        if any(sha(Path(path)) != digest for path, digest in self.source_hashes.items()):
            raise ValueError("production IR changed")
        if any(sha(path) != self.receipt["staged_ir_sha256"][name]
               for name, path in self.selected.items()):
            raise ValueError("staged IR changed")
        for mode, build in self.receipt["builds"].items():
            directory = self.root / mode
            if sha(directory / self.library_name) != build["library_sha256"]:
                raise ValueError("experimental DLL changed: " + mode)
            for record in build["selected_objects"].values():
                if sha(directory / "objects" / record["object"]) != record["sha256"]:
                    raise ValueError("experimental object changed: " + mode)
        profile = self.receipt["training_profile"]
        if (sha(self.root / "gameplay.profraw") != profile["raw_sha256"] or
                sha(self.root / "gameplay.profdata") != profile["merged_sha256"]):
            raise ValueError("guest training profile changed")
        load_inputs(self.metadata_path, self.original)
