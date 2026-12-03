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
import shutil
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


def exercised_guest_modules(counts, symbols):
    """One pass over llvm-profdata output; never confuse missing with zero."""
    by_symbol = {symbol.encode("ascii"): name for name, symbol in symbols.items()}
    if len(by_symbol) != len(symbols):
        raise ValueError("duplicate guest symbol")
    found = {}
    current = None
    for line in counts.splitlines():
        header = re.fullmatch(rb"  (\S+):", line)
        if header:
            current = by_symbol.get(header[1])
            continue
        block = re.fullmatch(rb"    Block counts: \[([^\]]*)\]", line)
        if block and current is not None:
            if current in found or not re.fullmatch(rb"\d+(?:,\s*\d+)*", block[1]):
                raise ValueError("invalid guest profile counts: " + current)
            found[current] = any(int(value) > 0 for value in re.findall(rb"\d+", block[1]))
            current = None
    missing = set(symbols) - found.keys()
    if missing:
        raise ValueError("missing guest profile records: " + ", ".join(sorted(missing)[:8]))
    return sorted(name for name, positive in found.items() if positive)


def profile_use_entries(records, control_records, replacements, control_directory):
    """Reuse cold matched-Clang objects; never mix in the original O5 cache."""
    if set(records) != set(control_records) or not set(replacements) <= set(records):
        raise ValueError("full guest PGO control inventory differs")
    return [replacements[name] if name in replacements else
            dict(control_records[name], object=str(control_directory / control_records[name]["object"]))
            for name in records]


def validate_thinlto_records(records, prior_records, public_symbols):
    if set(records) != set(prior_records) or set(records) != set(public_symbols):
        raise ValueError("ThinLTO reuse inventory differs")
    for name, row in prior_records.items():
        if (row["object"] != name + ".o" or
                row["experimental_ir_pgo"] != "thinlto" or
                row["ir_sha256"] != records[name]["ir_sha256"] or
                row["defined_symbols"] != public_symbols[name]):
            raise ValueError("ThinLTO reuse record differs: " + name)


class GuestPgo:
    def __init__(self, a, env, prior, library):
        if os.name != "nt":
            raise ValueError("guest IR PGO pilot requires Windows COFF")
        self.root = a.out / "guest-ir-pgo"
        self.root.mkdir()
        self.env = dict(env)
        self.env.pop("LLVM_PROFILE_FILE", None)
        self.jobs = a.jobs
        self.full = a.guest_pgo_all
        self.exercised = None
        self.library_name = library.name
        self.original = a.profile / "objects"
        self.metadata_path = a.profile / "ir" / "ee_functions.json"
        self.meta, self.manifest, functions, objects = load_inputs(self.metadata_path, self.original)
        self.cache = json.loads((a.profile / "translation-cache.json").read_bytes())
        self.original_manifest_sha256 = sha(self.original / "objects.json")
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
                if (hashlib.sha256(raw).hexdigest() != digest or
                        sha(a.profile / "ir" / name) != digest or
                        self.records[name]["ir_sha256"] != digest or
                        self.cache["ir_hashes"][name] != digest):
                    raise ValueError("captured source differs: " + name)
        # Full mode authenticates every dispatchable module against both
        # production receipts, not just the captured hot subset.
        selected_hashes = ({name: record["ir_sha256"] for name, record in self.records.items()}
                           if self.full else selection["modules"])
        import llvmlite.binding as llvm
        for index, (name, digest) in enumerate(selected_hashes.items(), 1):
            path = a.profile / "ir" / name
            raw = path.read_bytes()
            if (hashlib.sha256(raw).hexdigest() != digest or
                    self.records[name]["ir_sha256"] != digest or
                    self.cache["ir_hashes"][name] != digest):
                raise ValueError("source differs from production receipt: " + name)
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
            if index % 256 == 0 or index == len(selected_hashes):
                print(f"EE PGO source {index}/{len(selected_hashes)}", flush=True)
        self.receipt = {"production_cache_compatible": False, "full_inventory": self.full,
                        "original_manifest_sha256": self.original_manifest_sha256,
                        "source_sha256": self.source_hashes,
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

    def adopt_thinlto_control(self, prior_archive, input_hashes):
        """Reuse exact P22 Clang control and authenticated native glue."""
        saved = prior_archive.with_suffix("") / "guest-ir-pgo"
        with zipfile.ZipFile(prior_archive) as archive:
            prior = json.loads(archive.read("host-pgo-audit.json"))
            receipt = prior["guest_pgo"]
            if (prior["error"] is not None or prior["observed_equivalence"] is not True or
                    receipt["full_inventory"] is not True or len(prior["runs"]) != 5):
                raise ValueError("successful full P22 diagnostic required")
            if any(prior["input_sha256"].get(key) != digest for key, digest in input_hashes.items()):
                raise ValueError("P22 input identity differs")
            for key in ("source_sha256", "staged_ir_sha256", "compiler_flags",
                        "tool_versions", "original_native_target", "selection_sha256",
                        "original_manifest_sha256"):
                if receipt[key] != self.receipt[key]:
                    raise ValueError("P22 compilation identity differs: " + key)
            control = saved / "control" / self.library_name
            build = receipt["builds"]["control"]
            if (len(build["selected_objects"]) != len(self.records) or
                    set(build["selected_objects"]) != set(self.records) or
                    sha(control) != build["library_sha256"]):
                raise ValueError("saved P22 control DLL or inventory differs")
            for row in prior["runs"]:
                if row["arm"] in ("baseline", "control"):
                    if (row["ee_library_sha256"] != build["library_sha256"] or
                            row["image_sha256"] != hashlib.sha256(
                                archive.read(row["folder"] + "/gs-webgpu.ppm")).hexdigest()):
                        raise ValueError("P22 control evidence differs")
            # Copy only authenticated native dispatcher/runtime objects and
            # their cache receipts. No writes into the previous experiment.
            glue = {}
            prefix = "guest-ir-pgo/"
            dispatcher = sorted(name for name in archive.namelist()
                                if name.startswith(prefix + "common-cache.dll.dispatch")
                                and name.endswith(".o.json"))
            if not dispatcher:
                raise ValueError("P22 dispatcher receipts missing")
            for name in dispatcher:
                data = archive.read(name)
                relative = name[len(prefix):]
                obj = relative[:-5]
                glue[obj] = json.loads(data)["object_sha256"]
                target = self.root / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(data)
            runtime = "common-cache.dll.runtime-cache/runtime-objects.json"
            data = archive.read(prefix + runtime)
            runtime_rows = json.loads(data)["objects"]
            if len(runtime_rows) != 6:
                raise ValueError("P22 runtime inventory differs")
            target = self.root / runtime
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            for row in runtime_rows:
                glue["common-cache.dll.runtime-cache/" + row["path"]] = row["sha256"]
            for relative, digest in glue.items():
                source = saved / relative
                if sha(source) != digest:
                    raise ValueError("saved P22 native glue differs: " + relative)
                shutil.copy2(source, self.root / relative)
        self.receipt["thinlto_control"] = {"library_sha256": sha(control),
                                           "native_glue_sha256": glue,
                                           "prior_archive_sha256": sha(prior_archive),
                                           "prior_library_bytes": control.stat().st_size}
        self.save_receipt()
        return control

    def adopt_combined_inputs(self, p22_archive, p23_archive, input_hashes):
        """Authenticate previous profiles, bitcode and both single-variable DLLs."""
        p22_saved = p22_archive.with_suffix("") / "guest-ir-pgo"
        p23_saved = p23_archive.with_suffix("") / "guest-ir-pgo"
        with zipfile.ZipFile(p22_archive) as archive:
            p22 = json.loads(archive.read("host-pgo-audit.json"))
            receipt = p22["guest_pgo"]
            profile_receipt = receipt["training_profile"]
            raw = archive.read("guest-ir-pgo/gameplay.profraw")
            merged = archive.read("guest-ir-pgo/gameplay.profdata")
            if (hashlib.sha256(raw).hexdigest() != profile_receipt["raw_sha256"] or
                    hashlib.sha256(merged).hexdigest() != profile_receipt["merged_sha256"]):
                raise ValueError("P22 archived profile differs")
            if (sha(p22_saved / "gameplay.profdata") != profile_receipt["merged_sha256"] or
                    receipt["builds"]["use"]["flags"] != self.flags + [
                        "-fprofile-use=" + str(p22_saved / "gameplay.profdata"),
                        "-Werror=profile-instr-unprofiled"]):
                raise ValueError("P22 saved profile or compiler flags differ")
            profile = self.root / "gameplay.profdata"
            profile.write_bytes(merged)
            counts = self.counts(profile, self.root / "counts.log")
            self.exercised = exercised_guest_modules(counts, self.symbols)
            coverage = receipt["profile_coverage"]
            if (not self.exercised or coverage["instrumented_modules"] != len(self.records) or
                    coverage["exercised_module_names"] != self.exercised or
                    coverage["exercised_modules"] != len(self.exercised) or
                    coverage["unexercised_modules"] != len(self.records) - len(self.exercised)):
                raise ValueError("P22 profile coverage differs")
            pgo = p22_saved / "use" / self.library_name
            if (sha(pgo) != receipt["builds"]["use"]["library_sha256"] or
                    set(receipt["builds"]["use"]["selected_objects"]) != set(self.exercised)):
                raise ValueError("P22 PGO candidate differs")
            for row in p22["runs"]:
                if row["arm"] == "candidate":
                    if (row["ee_library_sha256"] != sha(pgo) or row["image_sha256"] !=
                            hashlib.sha256(archive.read(row["folder"] + "/gs-webgpu.ppm")).hexdigest()):
                        raise ValueError("P22 PGO replay identity differs")
        with zipfile.ZipFile(p23_archive) as archive:
            p23 = json.loads(archive.read("host-pgo-audit.json"))
            receipt = p23["guest_pgo"]
            if (p23["error"] is not None or p23["observed_equivalence"] is not True or
                    len(p23["runs"]) != 4 or p23["input_sha256"] != input_hashes or
                    receipt["thinlto_control"] != self.receipt["thinlto_control"] or
                    json.loads(archive.read("guest-ir-pgo/receipt.json")) != receipt):
                raise ValueError("successful matching P23 audit required")
            for key in ("source_sha256", "staged_ir_sha256", "compiler_flags",
                        "tool_versions", "original_native_target", "selection_sha256",
                        "original_manifest_sha256"):
                if receipt[key] != self.receipt[key]:
                    raise ValueError("P23 compilation identity differs: " + key)
            build = receipt["builds"]["thinlto"]
            if build["flags"] != self.flags + ["-flto=thin"]:
                raise ValueError("P23 ThinLTO compiler flags differ")
            self.thinlto_records = build["selected_objects"]
            validate_thinlto_records(self.records, self.thinlto_records, self.public_symbols)
            self.thinlto_objects = p23_saved / "thinlto" / "objects"
            manifest_bytes = archive.read("guest-ir-pgo/thinlto/objects/objects.json")
            if (self.thinlto_objects / "objects.json").read_bytes() != manifest_bytes:
                raise ValueError("P23 saved object manifest differs")
            manifest = json.loads(manifest_bytes)
            if ({Path(row["input"]).name: row for row in manifest["objects"]} != self.thinlto_records or
                    manifest.get("experimental_mixed_pipeline") != "clang-ir-pgo-thinlto" or
                    manifest.get("production_cache_compatible") is not False):
                raise ValueError("P23 object manifest differs")
            thinlto = p23_saved / "thinlto" / self.library_name
            if sha(thinlto) != build["library_sha256"]:
                raise ValueError("P23 saved ThinLTO DLL differs")
            for row in p23["runs"]:
                if row["image_sha256"] != hashlib.sha256(
                        archive.read(row["folder"] + "/gs-webgpu.ppm")).hexdigest():
                    raise ValueError("P23 framebuffer evidence differs")
                if row["arm"] == "candidate" and row["ee_library_sha256"] != sha(thinlto):
                    raise ValueError("P23 ThinLTO replay identity differs")
        self.verify_combined_objects()
        self.receipt["combined_profile"] = {
            "p22_archive_sha256": sha(p22_archive),
            "p23_archive_sha256": sha(p23_archive),
            "merged_sha256": sha(profile), "raw_sha256": profile_receipt["raw_sha256"],
            "pgo_library_sha256": sha(pgo), "thinlto_library_sha256": sha(thinlto),
            "thinlto_object_manifest_sha256": hashlib.sha256(manifest_bytes).hexdigest(),
            "exercised_modules": len(self.exercised),
            "exercised_module_names": self.exercised,
            "cold_modules": len(self.records) - len(self.exercised)}
        self.save_receipt()
        return profile, pgo, thinlto

    def verify_combined_objects(self):
        for name, record in self.thinlto_records.items():
            path = self.thinlto_objects / record["object"]
            if sha(path) != record["sha256"]:
                raise ValueError("saved P23 bitcode differs: " + name)
            with path.open("rb") as stream:
                if stream.read(4) not in (b"BC\xc0\xde", b"\xde\xc0\x17\x0b"):
                    raise ValueError("saved P23 object is not bitcode: " + name)

    def verify_thinlto_glue(self):
        for relative, digest in self.receipt["thinlto_control"]["native_glue_sha256"].items():
            if sha(self.root / relative) != digest:
                raise ValueError("ThinLTO changed native dispatcher/runtime glue: " + relative)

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
        elif mode == "thinlto":
            if not self.full or "thinlto_control" not in self.receipt:
                raise ValueError("ThinLTO requires authenticated full control")
            flags += ["-flto=thin"]
        elif mode == "use-thinlto":
            if not self.full or "combined_profile" not in self.receipt or profile is None:
                raise ValueError("combined PGO/ThinLTO requires authenticated profile")
            flags += ["-fprofile-use=" + str(profile), "-Werror=profile-instr-unprofiled",
                      "-flto=thin"]
        elif mode != "control":
            raise ValueError("invalid guest PGO build mode")

        def compile_one(item):
            name, source = item
            obj = obj_dir / (name + ".o")
            run_logged([self.clang, *flags, "-c", source, "-o", obj],
                       directory / (name + ".log"), self.env)
            if mode in ("thinlto", "use-thinlto"):
                with obj.open("rb") as stream:
                    if stream.read(4) not in (b"BC\xc0\xde", b"\xde\xc0\x17\x0b"):
                        raise ValueError("Clang did not produce LLVM bitcode: " + name)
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

        selected = self.selected
        if mode in ("use", "use-thinlto") and self.full:
            if not self.exercised:
                raise ValueError("full PGO requires nonzero guest profile coverage")
            selected = {name: self.selected[name] for name in self.exercised}
        replacements = {}
        with concurrent.futures.ThreadPoolExecutor(max_workers=self.jobs) as pool:
            # Bound pending work and report progress without a log per console line.
            items = sorted(selected.items())
            for first in range(0, len(items), 256):
                replacements.update(pool.map(compile_one, items[first:first + 256]))
                print(f"EE PGO {mode}: {len(replacements)}/{len(items)}", flush=True)
        if self.full and mode == "use":
            control_records = self.receipt["builds"]["control"]["selected_objects"]
            entries = profile_use_entries(self.records, control_records, replacements,
                                          self.root / "control" / "objects")
        elif mode == "use-thinlto":
            entries = profile_use_entries(self.records, self.thinlto_records, replacements,
                                          self.thinlto_objects)
        else:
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
        if getattr(self, "data_dispatch", False):
            command += ["--data-dispatch"]
        if mode == "generate":
            command += ["--guest-ir-pgo-training"]
        if mode in ("thinlto", "use-thinlto"):
            command += ["--guest-thinlto-jobs", str(self.jobs)]
        run_logged(command, directory / "link.log", self.env)
        link = json.loads(library.with_suffix(library.suffix + ".link.json").read_bytes())
        if (link["function_count"] != len(self.paths) or link["object_count"] != len(self.paths)
                or link["library_sha256"] != sha(library)):
            raise ValueError("guest PGO link inventory differs")
        if mode in ("thinlto", "use-thinlto"):
            if link.get("experimental_guest_thinlto") is not True:
                raise ValueError("ThinLTO link receipt missing")
            self.verify_thinlto_glue()
        self.receipt["builds"][mode] = {
            "flags": flags, "library_sha256": sha(library),
            "library_bytes": library.stat().st_size,
            "selected_objects": replacements, "unchanged_objects": len(entries) - len(replacements),
            "unchanged_object_source": ("matched-clang-thinlto" if mode == "use-thinlto"
                                        else "matched-clang-control" if self.full and mode == "use"
                                        else "production-o5")}
        self.save_receipt()
        return library

    def finish_profile(self, raw):
        merged = self.root / "gameplay.profdata"
        self.merge(raw, merged, self.root / "merge.log")
        counts = self.counts(merged, self.root / "counts.log")
        self.exercised = exercised_guest_modules(
            counts, {name: self.symbols[name] for name in self.selected})
        if not self.exercised or (not self.full and len(self.exercised) != len(self.selected)):
            raise ValueError("missing or unexercised selected guest profile")
        self.receipt["profile_coverage"] = {
            "instrumented_modules": len(self.selected),
            "exercised_modules": len(self.exercised),
            "unexercised_modules": len(self.selected) - len(self.exercised),
            "exercised_module_names": self.exercised}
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
        if "training_profile" in self.receipt:
            profile = self.receipt["training_profile"]
            if (sha(self.root / "gameplay.profraw") != profile["raw_sha256"] or
                    sha(self.root / "gameplay.profdata") != profile["merged_sha256"]):
                raise ValueError("guest training profile changed")
        elif "use-thinlto" in self.receipt["builds"]:
            combined = self.receipt["combined_profile"]
            if (sha(self.root / "gameplay.profdata") != combined["merged_sha256"] or
                    sha(self.thinlto_objects / "objects.json") != combined["thinlto_object_manifest_sha256"]):
                raise ValueError("combined profile or bitcode manifest changed")
            self.verify_combined_objects()
            self.verify_thinlto_glue()
        elif "thinlto" in self.receipt["builds"]:
            self.verify_thinlto_glue()
        else:
            raise ValueError("missing training evidence")
        if sha(self.original / "objects.json") != self.original_manifest_sha256:
            raise ValueError("production object manifest changed")
        load_inputs(self.metadata_path, self.original)
