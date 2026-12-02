"""P25: guest-only IR instrumentation of the authenticated P6 static VU1 inventory."""
import concurrent.futures
import json
import hashlib
import zipfile
from pathlib import Path
import re
import shutil
import subprocess

from ee_ir_pgo import exercised_guest_modules, run_logged, stage_identity
from replay_ee_dedup_experiment import sha
from vu1_register_pilot import host_configuration, receipt, save_runner
from vu1_reuse_probe import code_identity


def inventory_hashes(directory):
    return {p.relative_to(directory).as_posix(): sha(p)
            for p in directory.rglob("*") if p.is_file()}


def profile_program_symbols(count):
    if count <= 0:
        raise ValueError("empty VU1 inventory")
    return {f"program_{i}.ll": f"ee_vu1_program_{i}" for i in range(count)}


def training_link_config(config):
    """Link the IR profile runtime only; never instrument the C++ host."""
    key = "-DCMAKE_EXE_LINKER_FLAGS="
    previous = [arg[len(key):] for arg in config if arg.startswith(key)]
    if len(previous) > 1 or any("-fprofile" in arg.lower() for arg in config):
        raise ValueError("unexpected pre-existing host profiling flags")
    return [arg for arg in config if not arg.startswith(key)] + [
        key + ((previous[0] + " ") if previous else "") + "-fprofile-generate"]


def source_abi(path):
    """Use IR definitions, not compiler-emitted COFF constant-pool symbols."""
    import llvmlite.binding as llvm
    with llvm.create_context() as context, llvm.parse_assembly(
            path.read_text(encoding="utf-8"), context=context) as module:
        module.verify()
        # Generated VU1 programs have no externally visible aliases or ifuncs.
        # Reject such input rather than silently omit it from the ABI.
        if re.search(r"(?m)^@[^\n]*=\s*[^\n]*\b(?:alias|ifunc)\b", str(module)):
            raise ValueError("unsupported VU1 alias or ifunc")
        external = {llvm.Linkage.external, llvm.Linkage.weak_any, llvm.Linkage.weak_odr,
                    llvm.Linkage.linkonce_any, llvm.Linkage.linkonce_odr, llvm.Linkage.common,
                    llvm.Linkage.dllexport}
        return {value.name for value in [*module.functions, *module.global_variables]
                if not value.is_declaration and value.linkage in external
                and not value.name.startswith("llvm.")}


def symbol_evidence(required, original, defined, all_symbols, mode):
    """Require source ABI; expose changes to backend-generated object symbols."""
    unexpected_guest = {symbol for symbol in defined - required
                        if symbol.startswith("ee_vu1_")}
    profile_symbols = {symbol for symbol in all_symbols
                       if symbol.startswith(("__profc_", "__profd_", "__profn_",
                                             "__llvm_prf", "__llvm_profile", "__llvm_cov",
                                             ".lprf", ".lprfd", ".lprfc", ".lprfn"))}
    return {"source_abi": sorted(required), "defined": sorted(defined),
            "missing_abi": sorted(required - defined),
            "unexpected_guest_symbols": sorted(unexpected_guest),
            "removed_native_symbols": sorted(original - defined),
            "added_native_symbols": sorted(defined - original),
            "profile_symbols": sorted(profile_symbols),
            "accepted": (required <= defined and not unexpected_guest and
                         (mode == "generate" or not profile_symbols))}


def bitcode_object(path):
    with path.open("rb") as stream:
        return stream.read(4) in (b"BC\xc0\xde", b"\xde\xc0\x17\x0b")


def vu1_build_plan(mode, name, exercised):
    """Return the cold reuse source, or None for a fresh compilation."""
    if mode in ("use", "use-thinlto") and name not in exercised:
        return "control" if mode == "use" else "thinlto"
    return None


class Vu1Pgo:
    def __init__(self, a, env, prior, saved, reference_runner):
        self.root = a.out / "vu1-ir-pgo"
        self.root.mkdir()
        self.env = dict(env)
        self.jobs = a.jobs
        self.host_build = self.root / "host-build"
        root = Path(__file__).resolve().parents[1]
        config, original_receipt = host_configuration(root, a.vu1_pgo_build, self.host_build)
        original = receipt(original_receipt)
        if (sha(original_receipt) != prior["inputs"]["static_receipt"] or
                sha(original_receipt.parent / "vu1-objects.cmake") != prior["inputs"]["static_manifest"] or
                original["register_pilots"] or original["interpreter_only"]):
            raise ValueError("original P6 source inventory differs")
        self.p6 = saved / "packed-correction"
        self.p6_hashes = prior["host_pgo_build"]["guest_input_sha256"]
        if inventory_hashes(self.p6) != self.p6_hashes:
            raise ValueError("saved P6 inventory differs from P19")
        detail = json.loads((self.p6 / "p5t-inventory.json").read_bytes())
        if (detail["mode"] != "packed-correction" or
                detail["control_receipt_sha256"] != sha(original_receipt) or
                detail["table_sha256"] != original["table_sha256"] or
                len(detail["selected"]) != 2):
            raise ValueError("saved P6 correction identity differs")
        self.original_receipt = original_receipt
        self.original_receipt_hash = sha(original_receipt)
        self.rows = original["programs"]
        self.symbols = profile_program_symbols(len(self.rows))
        self.flags = original["compiler_flags"]
        compilers = [arg.split("=", 1)[1] for arg in config if arg.startswith("-DCMAKE_CXX_COMPILER=")]
        if len(compilers) != 1:
            raise ValueError("explicit Clang host toolchain required")
        self.cxx = Path(compilers[0]).resolve()
        self.clang = self.cxx.with_name("clang.exe")
        self.profdata = self.cxx.with_name("llvm-profdata.exe")
        self.nm = self.cxx.with_name("llvm-nm.exe")
        tools = (self.cxx, self.clang, self.profdata, self.nm)
        versions = {p.name: subprocess.check_output([str(p), "--version"], env=self.env,
                    stderr=subprocess.STDOUT).decode("utf-8", errors="replace") for p in tools}
        numbers = [re.search(r"(?i)\bversion\s+(\d+\.\d+\.\d+)", v) for v in versions.values()]
        if not all(numbers) or len({m[1] for m in numbers}) != 1:
            raise ValueError("VU1 PGO compiler tools differ")
        if "clang-cl" in self.cxx.name.lower():
            raise ValueError("P25 requires the Clang C++ driver, not clang-cl")
        if subprocess.check_output([str(self.clang), "--version"], text=True) != original["compiler"]:
            raise ValueError("VU1 compiler differs from original inventory")
        self.config = config + ["-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF",
                                "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=OFF",
                                "-DEE_HOST_RUNTIME_IPO=ON", "-DEE_HOST_RUNTIME_PGO=OFF"]
        self.reference_dependencies = {p.name: sha(p) for p in reference_runner.parent.glob("*.dll")}
        self.source = self.root / "ir"
        self.source.mkdir()
        self.staged = {}
        self.public = {}
        self.native_symbols = {}
        for i, row in enumerate(self.rows):
            name = f"program_{i}.ll"
            source = self.p6 / "ir" / name
            change = detail["selected"].get(str(i))
            if change:
                if (sha(source) != change["ir_sha256"] or
                        sha(self.p6 / row["object"]) != change["object_sha256"] or
                        change["original_ir_sha256"] != row["ir_sha256"] or
                        change["original_object_sha256"] != row["object_sha256"]):
                    raise ValueError("P6 corrected module differs: " + name)
            elif (sha(source) != row["ir_sha256"] or
                  sha(self.p6 / row["object"]) != row["object_sha256"]):
                raise ValueError("P6 unchanged module differs: " + name)
            if code_identity(source.read_text(encoding="utf-8")) != code_identity(
                    (original_receipt.parent / "ir" / name).read_text(encoding="utf-8")):
                raise ValueError("P6 guest code identity changed: " + name)
            dest = self.source / name
            dest.write_bytes(stage_identity(source.read_bytes(), name))
            self.staged[name] = sha(dest)
            self.native_symbols[name] = self.symbols_of(self.p6 / row["object"])
            self.public[name] = source_abi(dest)
            indexed = {f"ee_vu1_{kind}_{i}" for kind in ("aot_info", "aot_code", "program")}
            evidence = symbol_evidence(self.public[name], self.native_symbols[name],
                                       self.native_symbols[name], self.native_symbols[name], "control")
            if not indexed <= self.public[name] or not evidence["accepted"]:
                raise ValueError("VU1 external ABI differs: " + name + ": " + str(evidence))
        self.table = "table" + Path(self.rows[0]["object"]).suffix
        if sha(self.p6 / self.table) != original["table_sha256"]:
            raise ValueError("P6 registration table differs")
        self.result = {"p6_input_sha256": self.p6_hashes,
                       "original_static_receipt_sha256": self.original_receipt_hash,
                       "programs": self.rows, "staged_ir_sha256": self.staged,
                       "compiler_flags": self.flags, "tool_versions": versions,
                       "source_abi": {name: sorted(symbols) for name, symbols in self.public.items()},
                       "original_native_symbols": {name: sorted(symbols)
                                                   for name, symbols in self.native_symbols.items()},
                       "table_sha256": original["table_sha256"], "builds": {}}
        self.save()

    def save(self):
        (self.root / "receipt.json").write_text(json.dumps(self.result, indent=2) + "\n",
                                                encoding="utf-8")

    def symbols_of(self, obj, external_only=True):
        flags = ["--defined-only", "--extern-only"] if external_only else []
        raw = subprocess.check_output([str(self.nm), *flags, str(obj)],
                                      env=self.env, stderr=subprocess.STDOUT)
        return {line.split()[-1].decode("ascii") for line in raw.splitlines() if line.strip()}

    def adopt_profile(self, prior_archive, input_hashes, prior_archive_hash):
        """Authenticate P25 archived training; no need to keep its object directory."""
        with zipfile.ZipFile(prior_archive) as archive:
            prior = json.loads(archive.read("host-pgo-audit.json"))
            old = prior["vu1_pgo"]
            if (prior["schema"] != "ps2-vu1-ir-pgo-audit-v1" or prior["error"] is not None or
                    prior["observed_equivalence"] is not True or len(prior["runs"]) != 5 or
                    prior["input_sha256"] != input_hashes or
                    prior["prior_archive_sha256"] != prior_archive_hash or
                    json.loads(archive.read("vu1-ir-pgo/receipt.json")) != old):
                raise ValueError("successful matching P25 audit required")
            for key in ("p6_input_sha256", "original_static_receipt_sha256", "programs",
                        "staged_ir_sha256", "compiler_flags", "tool_versions", "source_abi",
                        "original_native_symbols", "table_sha256"):
                if old[key] != self.result[key]:
                    raise ValueError("P25 compilation identity differs: " + key)
            for row in prior["runs"]:
                if (row["returncode"] != 4 or row["image_sha256"] != hashlib.sha256(
                        archive.read(row["folder"] + "/gs-webgpu.ppm")).hexdigest()):
                    raise ValueError("P25 archived replay evidence differs")
            if len({row["image_sha256"] for row in prior["runs"]}) != 1:
                raise ValueError("P25 archived framebuffers differ")
            for filename, key in (("gameplay.profraw", "raw_sha256"),
                                  ("gameplay.profdata", "merged_sha256")):
                data = archive.read("vu1-ir-pgo/" + filename)
                if hashlib.sha256(data).hexdigest() != old["profile"][key]:
                    raise ValueError("P25 archived profile differs: " + filename)
                (self.root / filename).write_bytes(data)
        merged = self.root / "gameplay.profdata"
        counts = subprocess.check_output([str(self.profdata), "show", "--all-functions", "--counts",
                                          str(merged)], env=self.env, stderr=subprocess.STDOUT)
        (self.root / "counts.log").write_bytes(counts)
        if not re.search(rb"Instrumentation level: IR\b", counts):
            raise ValueError("P25 profile is not IR instrumentation")
        self.exercised = exercised_guest_modules(counts, self.symbols)
        if (not self.exercised or self.exercised != old["profile"]["exercised"] or
                old["profile"]["inventory_count"] != len(self.rows)):
            raise ValueError("P25 profile coverage differs")
        self.result["profile"] = old["profile"]
        self.result["profile_source_archive_sha256"] = sha(prior_archive)
        self.save()
        return merged

    def host_objects(self):
        return {path.relative_to(self.host_build).as_posix(): sha(path)
                for path in self.host_build.rglob("*.obj") if path.is_file()}

    def build(self, mode, profile=None):
        dest = self.root / mode
        dest.mkdir()
        flags = list(self.flags)
        if mode == "generate":
            flags += ["-fprofile-generate", "-fprofile-update=atomic"]
        elif mode in ("use", "use-thinlto"):
            flags += ["-fprofile-use=" + str(profile), "-Werror=profile-instr-out-of-date",
                      "-Werror=profile-instr-unprofiled"]
        elif mode not in ("control", "thinlto"):
            raise ValueError("unknown VU1 PGO mode")
        thin = mode in ("thinlto", "use-thinlto")
        if thin:
            flags += ["-flto=thin"]
        def compile_one(item):
            i, row = item
            name = f"program_{i}.ll"
            obj = dest / row["object"]
            reuse_source = vu1_build_plan(mode, name, getattr(self, "exercised", ()))
            reused = reuse_source is not None
            if reused:
                shutil.copy2(self.root / reuse_source / row["object"], obj)
                if sha(obj) != self.result["builds"][reuse_source]["objects"][name]["sha256"]:
                    raise ValueError("cold VU1 object differs: " + name)
            else:
                run_logged([self.clang, *flags, "-c", self.source / name, "-o", obj],
                           dest / (name + ".log"), self.env)
            if bitcode_object(obj) != thin:
                raise ValueError("VU1 native/bitcode object format differs: " + name)
            defined = self.symbols_of(obj)
            evidence = symbol_evidence(self.public[name], self.native_symbols[name], defined,
                                       self.symbols_of(obj, external_only=False), mode)
            (dest / (name + ".symbols.json")).write_text(
                json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
            if not evidence["accepted"]:
                raise ValueError("VU1 source ABI or instrumentation differs: " + name + ": " +
                                 str(evidence))
            return name, {"sha256": sha(obj), "bytes": obj.stat().st_size,
                          "object": obj.name, "reused_control": reused,
                          "symbol_evidence": evidence, "bitcode": thin,
                          "reuse_source": reuse_source}
        with concurrent.futures.ThreadPoolExecutor(max_workers=self.jobs) as pool:
            objects = dict(pool.map(compile_one, enumerate(self.rows)))
        for name in (self.table, "vu1-objects.cmake"):
            shutil.copy2(self.p6 / name, dest / name)
            if sha(dest / name) != sha(self.p6 / name):
                raise ValueError("VU1 registration input differs")
        config = self.config
        if mode == "generate":
            config = training_link_config(config)
        else:
            # Explicitly restore the original link flags after training.
            key = "-DCMAKE_EXE_LINKER_FLAGS="
            if not any(arg.startswith(key) for arg in config):
                config = [*config, key]
        config = [*config, "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(dest / "vu1-objects.cmake")]
        run_logged(config, dest / "configure.log", self.env)
        run_logged(["cmake", "--build", self.host_build, "--config", "Release", "--target",
                    "ee_game_runner", "--parallel", self.jobs, "--verbose"],
                   dest / "build.log", self.env)
        log = (dest / "build.log").read_bytes()
        if (b"-fprofile-instr-generate" in log or b"-fprofile-instr-use" in log or
                (mode == "generate" and b"-fprofile-generate" not in log) or
                (mode != "generate" and b"-fprofile-generate" in log)):
            raise ValueError("host/guest profiling link isolation failed")
        if b"-flto=thin" not in log or b"-fuse-ld=lld" not in log:
            raise ValueError("missing host ThinLTO/LLD evidence")
        host_objects = self.host_objects()
        if not host_objects:
            raise ValueError("missing compiled host objects")
        if "profile_source_archive_sha256" in self.result:
            baseline = self.result.get("host_object_sha256")
            if baseline is not None and baseline != host_objects:
                raise ValueError("host object inventory changed across P26 arms")
            self.result["host_object_sha256"] = host_objects
        runner = save_runner(self.host_build, self.root / ("runner-" + mode))
        if {p.name: sha(p) for p in runner.parent.glob("*.dll")} != self.reference_dependencies:
            raise ValueError("VU1 PGO shared dependencies differ from P19")
        self.result["builds"][mode] = {"flags": flags, "objects": objects,
                                      "runner_sha256": sha(runner),
                                      "runner_bytes": runner.stat().st_size}
        self.save()
        return runner

    def finish_profile(self, raw):
        merged = self.root / "gameplay.profdata"
        if not raw.is_file() or not raw.stat().st_size:
            raise ValueError("VU1 training emitted no profile")
        run_logged([self.profdata, "merge", "-o", merged, raw], self.root / "merge.log", self.env)
        counts = subprocess.check_output([str(self.profdata), "show", "--all-functions", "--counts",
                                          str(merged)], env=self.env, stderr=subprocess.STDOUT)
        (self.root / "counts.log").write_bytes(counts)
        if not re.search(rb"Instrumentation level: IR\b", counts):
            raise ValueError("VU1 profile is not IR instrumentation")
        self.exercised = exercised_guest_modules(counts, self.symbols)
        if not self.exercised:
            raise ValueError("no VU1 programs exercised")
        self.result["profile"] = {"raw_sha256": sha(raw), "merged_sha256": sha(merged),
                                  "exercised": self.exercised, "inventory_count": len(self.rows)}
        self.save()
        return merged

    def verify(self):
        if (inventory_hashes(self.p6) != self.p6_hashes or
                sha(self.original_receipt) != self.original_receipt_hash or
                any(sha(self.source / name) != digest for name, digest in self.staged.items())):
            raise ValueError("VU1 PGO input changed")
        for mode, build in self.result["builds"].items():
            dest = self.root / mode
            if (any(sha(dest / obj["object"]) != obj["sha256"] for obj in build["objects"].values()) or
                    sha(self.root / ("runner-" + mode) / "ee_game_runner.exe") != build["runner_sha256"] or
                    sha(dest / self.table) != self.result["table_sha256"]):
                raise ValueError("VU1 PGO output changed: " + mode)
        if ("host_object_sha256" in self.result and
                self.host_objects() != self.result["host_object_sha256"]):
            raise ValueError("P26 host objects changed")
        for name in ("raw", "merged"):
            path = self.root / ("gameplay.profraw" if name == "raw" else "gameplay.profdata")
            if sha(path) != self.result["profile"][name + "_sha256"]:
                raise ValueError("VU1 profile changed")
