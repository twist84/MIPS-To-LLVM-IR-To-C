"""P20: authenticated P19 per-program VU1 selection for static retail relinking."""
import hashlib
import json
import re
import shutil
import statistics
import subprocess
import zipfile

from vu1_isolated_replay import TARGETS, P14_CAPTURE_SHA, dynamic_ir, load_corpus
import vu1_fmac_outline as outline
from spu2_phase_experiment import flags as clock_flags
from vu1_clz_experiment import inventory_hashes

P19_SHA = "641482e64004af9493a491d8e3331402f17b314ecfa3d69568ceb6959c9cd4cf"
EXACT = "vu1-final-exact"
APPROX = "vu1-final-approx"
EXACT_POLICIES = {52: "flags-local", 49: "flags-local", 28: "flags-local",
                  44: "accurate", 46: "flags-local"}
APPROX_POLICIES = {52: "flags-local-arithmetic", 49: "flags-local-arithmetic",
                   28: "flags-arithmetic", 44: "flags-arithmetic",
                   46: "flags-local-noalias-arithmetic"}
POLICIES = ("accurate", "flags-local", "flags-local-noalias", "flags-arithmetic",
            "flags-local-arithmetic", "flags-local-noalias-arithmetic")
COUNTS = {52: 10, 49: 8, 28: 6, 44: 7, 46: 6}
SYMBOLS = ("ee_vu1_aot_info", "ee_vu1_aot_code", "ee_vu1_program")
require = outline.require


def sha(data):
    return hashlib.sha256(data).hexdigest()


def static_ir(source, index):
    """Reverse ONLY the isolated fixture's export rewrite, not its optimizations."""
    source = source.replace("\r\n", "\n")
    for name in SYMBOLS:
        pattern = rf"(?m)^define dso_local dllexport (ptr|i32) @{name}\("
        source, count = re.subn(pattern, rf"define dso_local hidden \1 @{name}_{index}(", source)
        require(count == 1 and re.search(rf"@{name}\(", source) is None,
                "unexpected isolated export: " + name)
    return source


def audit(path, manifest, clang):
    require(outline.digest(path) == P19_SHA, "P19 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(len(archive.namelist()) == len(set(archive.namelist())) and archive.testzip() is None,
                "P19 CRC or duplicate entry")
        receipt = json.loads(archive.read("replay-results.json"))
        require(receipt["archive_sha256"] == P14_CAPTURE_SHA and receipt["capture_source"] == manifest["source"]
                and receipt["final_vu1"] and receipt["error"] is None and receipt["march"] == "native"
                and receipt["rounds"] == 3 and tuple(receipt["policies"]) == POLICIES,
                "P19 replay provenance differs")
        require(outline.digest(clang) == receipt["clang_sha256"] and
                subprocess.check_output([str(clang), "--version"], text=True) == receipt["compiler"],
                "P19 toolchain differs")
        captures = {row["path"]: row for row in manifest["records"]}
        require(len(captures) == 37 and all(sum(r["index"] == index for r in captures.values()) == count
                                           for index, count in COUNTS.items()), "P14 capture counts differ")
        expected = {(name, policy, round_) for name in captures for policy in POLICIES for round_ in (1, 2, 3)}
        seen = set()
        totals = {}
        groups = {}
        for row in receipt["rows"]:
            key = (row["capture"], row["policy"], row["round"])
            require(key in expected and key not in seen, "unexpected or duplicate P19 measurement")
            seen.add(key)
            captured = captures[row["capture"]]
            for field in ("pc", "code_fnv1a64", "ordinal"):
                require(row[field] == captured[field], "P19 record identity differs")
            stem = f'{row["pc"]:04x}-{row["code_fnv1a64"]}-{row["ordinal"]:012d}-{row["policy"]}-r{row["round"]}'
            raw = json.loads(archive.read(stem + ".stdout.log"))
            require(set(raw) == {"pc", "code_fnv1a64", "ordinal", "repetitions", "elapsed_ns", "pairs",
                                 "native_runs", "fallbacks", "state_match", "data_match", "path_match",
                                 "issue_match", "kick_match"} and
                    all(row[k] == v for k, v in raw.items()) and not archive.read(stem + ".stderr.log"),
                    "P19 raw execution receipt differs")
            require(row["repetitions"] == 2048 and row["native_runs"] == 2049 and row["fallbacks"] == 0
                    and row["pairs"] == captured["pairs"] * 2048 and row["elapsed_ns"] > 0
                    and row["issue_match"] and row["kick_match"], "P19 execution coverage differs")
            if row["policy"] in POLICIES[:3]:
                require(all(row[k] for k in ("state_match", "data_match", "path_match")), "P19 exact mismatch")
            group = (captured["index"], row["policy"], row["round"])
            totals[group] = totals.get(group, 0) + row["elapsed_ns"]
            groups.setdefault(f'{captured["index"]}/{row["policy"]}', []).append(row)
        require(seen == expected and sum(r["pairs"] for r in receipt["rows"]) == 1286959104,
                "P19 incomplete matrix")
        require(set(receipt["libraries"]) == {f"{index}/{policy}" for index in COUNTS for policy in POLICIES},
                "P19 library inventory differs")
        require(set(receipt["summary"]) == set(groups), "P19 aggregate inventory differs")
        for key, rows in groups.items():
            aggregate = receipt["summary"][key]
            require(aggregate == {"captures": len({r["capture"] for r in rows}),
                                  "measurements": len(rows),
                                  "pairs": sum(r["pairs"] for r in rows),
                                  "elapsed_ns": sum(r["elapsed_ns"] for r in rows),
                                  "median_ns_per_pair": statistics.median(r["elapsed_ns"] / r["pairs"] for r in rows),
                                  **{f"{field}_mismatches": sum(not r[f"{field}_match"] for r in rows)
                                     for field in ("state", "data", "path", "issue")}},
                    "P19 aggregate receipt differs")
        ir = {}
        for key, evidence in receipt["libraries"].items():
            name = key.replace("/", "-")
            data = archive.read(name + ".ll")
            require(sha(data) == evidence["ir_sha256"] and
                    sha(archive.read(name + ".dll")) == evidence["library_sha256"], "P19 artifact differs")
            ir[key] = data.decode("utf-8")
        for selection in (EXACT_POLICIES, APPROX_POLICIES):
            for index, policy in selection.items():
                if policy != "accurate":
                    require(all(totals[index, policy, r] < totals[index, "accurate", r] for r in (1, 2, 3)),
                            "P19 selected policy lacks round repeatability")
        return ir, receipt


def prepare(native, inventory, native_prior, compiler, profdata, out, capture_archive, p19_archive):
    require(outline.digest(native_prior) == outline.NATIVE_SHA, "accepted native archive differs")
    with zipfile.ZipFile(native_prior) as archive:
        retained = json.loads(archive.read("host-pgo-replay.json"))
    require(inventory == retained["candidate_inventory_sha256"] and
            {"compiler": outline.digest(compiler), "profdata": outline.digest(profdata)} == retained["tool_sha256"],
            "P20 native inventory or tools differ")
    flags = retained["native_target_inventory"]["native_flags"]
    require(flags == ["-O3", "-Wno-override-module", "-march=native"], "P20 native flags differ")
    clang, nm = (compiler.with_name(name + ".exe") for name in ("clang", "llvm-nm"))
    audit_dir = out / "native-final-audit"
    audit_dir.mkdir()
    manifest = load_corpus(capture_archive, P14_CAPTURE_SHA, audit_dir)
    ir, receipt = audit(p19_archive, manifest, clang)

    def exports(obj):
        lines = subprocess.check_output([str(nm), "--defined-only", "--extern-only", str(obj)], text=True)
        return {line.split()[-1] for line in lines.splitlines()
                if line.split() and line.split()[-1].startswith("ee_vu1_")}

    reproduction = {}
    for index in COUNTS:
        source = native / f"ir/program_{index}.ll"
        obj = native / f"program_{index}.obj"
        for path in (source, obj):
            require(outline.digest(path) == manifest["native_inventory"][f"replay-inputs/{path.name}"],
                    "P14 and retained static artifact differ")
        control = dynamic_ir(source.read_text(encoding="utf-8"), index, "accurate", True)
        require(control == ir[f"{index}/accurate"].replace("\r\n", "\n"),
                "P19 control IR does not reproduce retained static source")
        require(exports(obj) == {f"{symbol}_{index}" for symbol in SYMBOLS}, "static ABI differs")
        rebuilt = audit_dir / f"control-{index}.obj"
        outline.logged([clang, *flags, "-c", source, "-o", rebuilt], audit_dir / f"control-{index}.log")
        reproduction[index] = outline.coff_reproduction(obj.read_bytes(), rebuilt.read_bytes(), outline.digest(obj))

    candidates, evidence = {}, {}
    for arm, selection in ((EXACT, EXACT_POLICIES), (APPROX, APPROX_POLICIES)):
        folder = out / ("inventory-" + arm)
        for name in inventory:
            dest = folder / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(native / name, dest)
        require(inventory_hashes(folder) == inventory, "P20 candidate copy differs")
        changed = set()
        for index, policy in selection.items():
            if policy == "accurate":
                continue
            ir_name, obj_name = f"ir/program_{index}.ll", f"program_{index}.obj"
            selected = static_ir(ir[f"{index}/{policy}"], index)
            require(dynamic_ir(selected, index, "accurate", True) ==
                    ir[f"{index}/{policy}"].replace("\r\n", "\n"), "static export reversal differs")
            (folder / ir_name).write_text(selected, encoding="utf-8")
            outline.logged([clang, *flags, "-c", folder / ir_name, "-o", folder / obj_name],
                           audit_dir / f"{arm}-{index}.log")
            require(exports(folder / obj_name) == {f"{symbol}_{index}" for symbol in SYMBOLS},
                    "P20 candidate ABI differs")
            changed.update((ir_name, obj_name))
        actual = inventory_hashes(folder)
        require(set(actual) == set(inventory) and
                {name for name in inventory if actual[name] != inventory[name]} == changed,
                "P20 changed unexpected inventory")
        candidates[arm] = folder, actual
        evidence[arm] = {"policies": selection, "inventory_sha256": actual}
    require(inventory_hashes(native) == inventory, "P20 original inventory changed")
    return candidates, {"p19_sha256": P19_SHA, "p14_sha256": P14_CAPTURE_SHA,
                        "flags": flags, "candidates": evidence, "profiled": False,
                        "control_reproduction": reproduction}


def matrix(eligible):
    names = ["field-join", *eligible]
    require(set(eligible) == {EXACT, APPROX} and len(names) == len(set(names)), "invalid P20 arms")
    for repeat in range(len(names)):
        for arm in names[repeat:] + names[:repeat]:
            yield "vu1-final-retail", repeat + 1, arm, True, 0, clock_flags("field-join", True)


def coverage(folder):
    report = json.loads((folder / "report.json").read_text(encoding="utf-8"))
    rows = [row for row in report["vu1_aot"]["program_profiles"]
            if (row["pc"], row["code_fnv1a64"]) in TARGETS and
            row["library_index"] == TARGETS[row["pc"], row["code_fnv1a64"]] and row["native_pairs"] > 0
            and row["native_runs"] > 0]
    require(len(rows) == len(COUNTS) and {row["library_index"] for row in rows} == set(COUNTS),
            "P20 target native execution not demonstrated")
    return rows
