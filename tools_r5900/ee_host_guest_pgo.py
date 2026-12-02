"""P27: reuse authenticated host and EE PGO binaries without rebuilding."""
import hashlib
import json
import zipfile

from replay_ee_dedup_experiment import sha


def combined_order():
    """Three deterministic A/A/H/E/B blocks, rotating the measured variants."""
    orders = (
        ("baseline", "host_pgo", "ee_pgo", "candidate", "control"),
        ("candidate", "control", "ee_pgo", "host_pgo", "baseline"),
        ("ee_pgo", "baseline", "candidate", "control", "host_pgo"),
    )
    return [(group, variant, variant if group == 1 else f"{variant}-{group}")
            for group, order in enumerate(orders, 1) for variant in order]


def require_full_pgo_inventory(receipt, production_names):
    control = receipt["builds"]["control"]
    use = receipt["builds"]["use"]
    coverage = receipt["profile_coverage"]
    exercised = coverage["exercised_module_names"]
    names = set(production_names)
    if (receipt["full_inventory"] is not True or not names or not exercised or
            len(exercised) != len(set(exercised)) or
            set(control["selected_objects"]) != names or
            set(use["selected_objects"]) != set(exercised) or
            not set(exercised) <= names or
            coverage["instrumented_modules"] != len(names) or
            coverage["exercised_modules"] != len(exercised) or
            coverage["unexercised_modules"] != len(names) - len(exercised) or
            use["unchanged_objects"] != len(names) - len(exercised) or
            use["unchanged_object_source"] != "matched-clang-control"):
        raise ValueError("P22 full guest PGO inventory differs")
    return len(names), len(exercised)


def adopt_ee_pgo(archive_path, profile, original_library, hashes, prior_archive_hash, output):
    """Use relative saved-binary paths; old absolute receipt paths are not trusted."""
    saved = archive_path.with_suffix("") / "guest-ir-pgo"
    reference = output / "p22-reference"
    with zipfile.ZipFile(archive_path) as archive:
        audit = json.loads(archive.read("host-pgo-audit.json"))
        receipt = audit["guest_pgo"]
        if (audit["schema"] != "ps2-guest-ir-pgo-audit-v1" or
                audit["error"] is not None or audit["observed_equivalence"] is not True or
                audit["prior_archive_sha256"] != prior_archive_hash or
                any(audit["input_sha256"].get(key) != value for key, value in hashes.items()) or
                json.loads(archive.read("guest-ir-pgo/receipt.json")) != receipt):
            raise ValueError("successful matching P22 audit required")
        manifest_path = profile / "objects" / "objects.json"
        manifest = json.loads(manifest_path.read_bytes())
        if (sha(manifest_path) != receipt["original_manifest_sha256"] or
                manifest["optimization_level"] != 5 or
                manifest.get("experimental_mixed_pipeline") or
                manifest["native_target"] != receipt["original_native_target"]):
            raise ValueError("P22 production manifest identity differs")
        from pathlib import Path
        names = [Path(row["input"]).name for row in manifest["objects"]]
        if len(names) != len(set(names)):
            raise ValueError("duplicate production guest module")
        total, exercised = require_full_pgo_inventory(receipt, names)
        libraries = {}
        for mode in ("control", "use"):
            build = receipt["builds"][mode]
            library = saved / mode / original_library.name
            if sha(library) != build["library_sha256"] or library.stat().st_size != build["library_bytes"]:
                raise ValueError("saved P22 DLL differs: " + mode)
            libraries[mode] = library
        if len({sha(original_library), sha(libraries["control"]), sha(libraries["use"])}) != 3:
            raise ValueError("expected three distinct EE DLLs")
        for filename, key in (("gameplay.profraw", "raw_sha256"),
                              ("gameplay.profdata", "merged_sha256")):
            if hashlib.sha256(archive.read("guest-ir-pgo/" + filename)).hexdigest() != receipt["training_profile"][key]:
                raise ValueError("P22 archived profile identity differs: " + filename)
        arms = {row["arm"]: row for row in audit["runs"]}
        if len(audit["runs"]) != 5 or set(arms) != {"original", "baseline", "control", "training", "candidate"}:
            raise ValueError("P22 deterministic execution inventory differs")
        expected = {"original": hashes["ee_library"],
                    "baseline": receipt["builds"]["control"]["library_sha256"],
                    "control": receipt["builds"]["control"]["library_sha256"],
                    "training": receipt["builds"]["generate"]["library_sha256"],
                    "candidate": receipt["builds"]["use"]["library_sha256"]}
        image_hashes = set()
        for name, row in arms.items():
            image = archive.read(name + "/gs-webgpu.ppm")
            digest = hashlib.sha256(image).hexdigest()
            if (row["folder"] != name or row["returncode"] != 4 or
                    row["runner_sha256"] != hashes["control_runner_sha256"] or
                    row["ee_library_sha256"] != expected[name] or row["image_sha256"] != digest):
                raise ValueError("P22 replay identity differs: " + name)
            image_hashes.add(digest)
        if len(image_hashes) != 1:
            raise ValueError("P22 actual framebuffer bytes differ")
        reference.mkdir()
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            (reference / name).write_bytes(archive.read("baseline/" + name))
    evidence = {"archive_sha256": sha(archive_path), "control_dll_sha256": sha(libraries["control"]),
                "pgo_dll_sha256": sha(libraries["use"]), "full_inventory": total,
                "exercised_modules": exercised, "reference_image_sha256": next(iter(image_hashes)),
                "reference_sha256": {name: sha(reference / name) for name in (
                    "report.json", "stdout.log", "gs-webgpu.ppm")},
                "production_manifest_sha256": sha(manifest_path),
                "saved_binaries_only": True, "training_performed": False}
    return libraries["control"], libraries["use"], reference, evidence


def authenticate_p27(archive_path, hashes, prior_archive_hash, evidence):
    """Require the completed deterministic matrix on exactly these saved binaries."""
    with zipfile.ZipFile(archive_path) as archive:
        audit = json.loads(archive.read("host-pgo-audit.json"))
        if (audit["schema"] != "ps2-host-ee-pgo-combined-audit-v1" or
                audit["error"] is not None or audit["observed_equivalence"] is not True or
                audit["input_sha256"] != hashes or
                audit["prior_archive_sha256"] != prior_archive_hash or
                audit["combined_pgo"] != evidence):
            raise ValueError("matching successful P27 deterministic audit required")
        expected = [(0, "original", "original"), *combined_order()]
        if [(row["group"], row["variant"], row["folder"]) for row in audit["runs"]] != expected:
            raise ValueError("P27 run inventory differs")
        for row in audit["runs"]:
            variant = row["variant"]
            runner = ("candidate_runner_sha256" if variant in ("host_pgo", "candidate")
                      else "control_runner_sha256")
            dll = ("p22_pgo_library" if variant in ("ee_pgo", "candidate") else
                   "ee_library" if variant == "original" else "p22_control_library")
            image = hashlib.sha256(archive.read(row["folder"] + "/gs-webgpu.ppm")).hexdigest()
            if (row["returncode"] != 4 or row["runner_sha256"] != hashes[runner] or
                    row["ee_library_sha256"] != hashes[dll] or
                    row["image_sha256"] != image or image != evidence["reference_image_sha256"] or
                    not audit["reference_comparisons"][row["folder"]]["observed_equivalence"]):
                raise ValueError("P27 deterministic replay differs: " + row["folder"])
    return sha(archive_path)


def authenticate_async_reference(archive_path, prior, expected_hash):
    if sha(archive_path) != expected_hash:
        raise ValueError("P10 archive identity differs from P22")
    with zipfile.ZipFile(archive_path) as archive:
        capture = json.loads(archive.read("gameplay-throughput.json"))
        if (capture["schema"] != "ps2-gameplay-throughput-v1" or capture["error"] is not None or
                not capture["attribution_only"] or len(capture["runs"]) != 1 or
                any(capture["inputs"].get(key) != prior["inputs"].get(key) for key in
                    ("elf", "ee_library", "static_receipt", "static_manifest", "memcard",
                     "translation_cache", "ee_metadata", "recording")) or
                capture["pad_script"] != prior["pad_script"] or
                capture["reference_rtc"] != prior["reference_rtc"] or
                capture["requested_fields"] != prior["requested_fields"]):
            raise ValueError("P10 asynchronous workload differs")
        row = capture["runs"][0]
        image = hashlib.sha256(archive.read(row["folder"] + "/gs-webgpu.ppm")).hexdigest()
        if (row["arm"] != "ee-pc-profile" or row["returncode"] != 4 or row.get("error") or
                row["image_sha256"] != image or image != prior["p10_reference_image_sha256"]):
            raise ValueError("P10 asynchronous reference image differs")
    return {key: row[key] for key in ("image_sha256", "final_fields", "pad_polls", "scripted_polls",
                                       "script_steps", "vif1_starts", "native_pairs")}


def async_reference_evidence(row, reference):
    return {"reference_image_match": row["image_sha256"] == reference["image_sha256"],
            "reference_work_match": all(row[key] == reference[key] for key in
                                        ("final_fields", "pad_polls", "scripted_polls", "script_steps")),
            "reference_native_pair_delta_percent": (row["native_pairs"] / reference["native_pairs"] - 1) * 100,
            "reference_vif_start_delta_percent": (row["vif1_starts"] / reference["vif1_starts"] - 1) * 100}


def async_group_result(controls, candidate):
    """Keep measurements distinct from the original exact image/work admission gate."""
    from ee_fastmem_evidence import fastmem_comparability
    rows = [dict(row, arm=name) for row, name in zip(controls, ("baseline", "control"))]
    result = fastmem_comparability(rows, candidate)
    all_rows = [*rows, candidate]
    result["comparisons"] = {}
    metrics = {
        "wall_seconds": ([row["wall_seconds"] for row in all_rows], False),
        **{key: ([row["host_core"][key] for row in all_rows], False)
           for key in ("ee_cpu_100ns", "vu1_cpu_100ns", "process_cpu_100ns")},
        **{prefix + key: ([row[window][key] for row in all_rows], True)
           for prefix, window in (("late_", "window"), ("final_", "final_dispatch_window"))
           for key in ("guest_fields_per_second", "presents_per_second")},
    }
    for name, (values, higher_is_better) in metrics.items():
        x, y, z = values
        mean = (x + y) / 2
        if mean <= 0:
            raise ValueError("missing async performance measurement: " + name)
        gain = (z - mean) if higher_is_better else (mean - z)
        result["comparisons"][name] = {"aa_percent": abs(x - y) / mean * 100,
                                         "gain_percent": gain / mean * 100}
    return result


def scheduling_policies():
    """P29 repair: use effective policies supported by the saved P19 runners.

    Both deterministic join modes force a field join and disable VIF1
    batching. Compare them against a matched field-join/batch-off control,
    not against the impossible requested flags from the original P29.
    """
    base = {"PS2_GS_ASYNC": "1", "PS2_VU1_JOIN_AT_FIELD": "1",
            "PS2_VU1_DETERMINISTIC_JOIN": "0", "PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN": "0",
            "PS2_VIF1_BATCH_VU1_LAUNCHES": "0"}
    return {
        "field-batch-off": base,
        "observation-join": dict(base, PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="1"),
        "first-service-join": dict(base, PS2_VU1_DETERMINISTIC_JOIN="1"),
        "observation-gs-sync": dict(base, PS2_GS_ASYNC="0",
                                    PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="1"),
        "deterministic": dict(base, PS2_GS_ASYNC="0", PS2_VU1_DETERMINISTIC_JOIN="1"),
    }


def scheduling_order():
    return [(policy, variant, policy + "-" + variant)
            for index, policy in enumerate(scheduling_policies())
            for variant in (("baseline", "candidate") if index % 2 == 0
                            else ("candidate", "baseline"))]



def authenticate_p28(archive_path, hashes, prior_archive_hash, evidence, reference):
    """Authenticate completed but rejected async evidence, not its timings as a gate."""
    with zipfile.ZipFile(archive_path) as archive:
        audit = json.loads(archive.read("host-pgo-audit.json"))
        if (audit["schema"] != "ps2-host-ee-pgo-async-v1" or audit["error"] is not None or
                audit["input_sha256"] != hashes or audit["prior_archive_sha256"] != prior_archive_hash or
                audit["combined_pgo"] != evidence or audit["asynchronous_reference"] != reference or
                audit["async_comparable"] != {"host_pgo": False, "ee_pgo": False, "candidate": False}):
            raise ValueError("matching completed rejected P28 audit required")
        expected = [(0, "original", "original"), *combined_order()]
        if [(row["group"], row["variant"], row["folder"]) for row in audit["runs"]] != expected:
            raise ValueError("P28 run inventory differs")
        for row in audit["runs"]:
            variant = row["variant"]
            runner = ("candidate_runner_sha256" if variant in ("host_pgo", "candidate")
                      else "control_runner_sha256")
            dll = ("p22_pgo_library" if variant in ("ee_pgo", "candidate") else
                   "ee_library" if variant == "original" else "p22_control_library")
            digest = hashlib.sha256(archive.read(row["folder"] + "/gs-webgpu.ppm")).hexdigest()
            if (row["returncode"] != 4 or row["runner_sha256"] != hashes[runner] or
                    row["ee_library_sha256"] != hashes[dll] or row["image_sha256"] != digest):
                raise ValueError("P28 replay identity differs: " + row["folder"])
    return sha(archive_path)


def authenticate_p29(archive_path, hashes, prior_archive_hash, evidence, reference):
    """Authenticate the effective-policy screen and every saved-binary replay."""
    with zipfile.ZipFile(archive_path) as archive:
        audit = json.loads(archive.read("host-pgo-audit.json"))
        if (audit["schema"] != "ps2-host-ee-pgo-scheduling-v1" or
                audit["scheduling_revision"] != "effective-join-policies-v2" or
                audit["error"] is not None or audit["input_sha256"] != hashes or
                audit["prior_archive_sha256"] != prior_archive_hash or
                audit["combined_pgo"] != evidence or audit["asynchronous_reference"] != reference or
                audit["scheduling_policies"] != scheduling_policies()):
            raise ValueError("matching P29 effective-policy audit required")
        if [(row["policy"], row["variant"], row["folder"]) for row in audit["runs"]] != scheduling_order():
            raise ValueError("P29 run inventory differs")
        for row in audit["runs"]:
            variant, policy = row["variant"], row["policy"]
            runner = "candidate_runner_sha256" if variant == "candidate" else "control_runner_sha256"
            dll = "p22_pgo_library" if variant == "candidate" else "p22_control_library"
            digest = hashlib.sha256(archive.read(row["folder"] + "/gs-webgpu.ppm")).hexdigest()
            exact = policy != "field-batch-off"
            if (row["returncode"] != 4 or row["runner_sha256"] != hashes[runner] or
                    row["ee_library_sha256"] != hashes[dll] or row["image_sha256"] != digest or
                    row["scheduling"] != scheduling_policies()[policy] or
                    audit["reference_comparisons"][row["folder"]]["observed_equivalence"] != exact or
                    (exact and digest != evidence["reference_image_sha256"])):
                raise ValueError("P29 replay identity differs: " + row["folder"])
        for policy in ("observation-join", "first-service-join", "observation-gs-sync", "deterministic"):
            if not audit["policy_pairs"][policy]["exact_deterministic_reference"]:
                raise ValueError("P29 correct scheduling policy missing: " + policy)
    return sha(archive_path)


def observation_order():
    orders = (("baseline", "candidate", "control"),
              ("candidate", "control", "baseline"),
              ("control", "baseline", "candidate"))
    result = [(group, variant, f"r{group}-{variant}", "none")
              for group, order in enumerate(orders, 1) for variant in order]
    return result + [(0, "baseline", "profile-baseline", "ee"),
                     (0, "candidate", "profile-candidate", "ee"),
                     (0, "candidate", "overlap-candidate", "overlap")]


def native_overlap_diagnostic(worker):
    """Zero overlap is valid evidence under an observation join."""
    keys = ("ee_native_overlap_wall_ns", "ee_native_overlap_intervals",
            "ee_native_pending_boundaries", "ee_native_completed_at_entry",
            "ee_native_completed_at_exit")
    if worker["native_overlap_profile"] is not True:
        raise ValueError("native overlap diagnostics not enabled")
    result = {key: worker[key] for key in keys}
    if (any(type(value) is not int or value < 0 for value in result.values()) or
            result["ee_native_completed_at_entry"] > result["ee_native_pending_boundaries"]):
        # A job submitted within native MMIO can complete at boundary exit
        # without having been pending at entry. Exit counts are independent.
        raise ValueError("invalid native overlap diagnostic counters")
    return result


def observation_profile_evidence(folder, report):
    """Attribute measured runner scopes; exclude instrumented runs from throughput."""
    from replay_ee_graphics_profile import check_accounting
    from run_gameplay_throughput import profile_attribution
    result = profile_attribution(folder, "ee-profile", report["dispatches"])
    check_accounting(result["runner_profile"])
    if not result["complete_late_intervals"]:
        raise ValueError("missing late profile intervals")
    for interval in result["complete_late_intervals"]:
        check_accounting(interval)
    return result


def worker_attribution_order():
    return [("observation-join", "baseline", "worker-observation-baseline"),
            ("observation-join", "candidate", "worker-observation-candidate"),
            ("first-service-join", "candidate", "worker-first-service-candidate"),
            ("first-service-join", "baseline", "worker-first-service-baseline")]


def worker_profile_diagnostic(worker):
    """Only this counter is additionally excluded by worker-only profiling."""
    keys = ("compiled_attempted_pairs", "compiled_exclusive_ns", "xgkick_exclusive_ns")
    if any(type(worker[key]) is not int or worker[key] < 0 for key in keys):
        raise ValueError("invalid VU1 worker profile")
    if (not 0 < worker["compiled_attempted_pairs"] <= worker["attempted_pairs"] or
            not 0 < worker["compiled_exclusive_ns"] <= worker["worker_execution_ns"] or
            worker["xgkick_exclusive_ns"] + worker["compiled_exclusive_ns"] >
            worker["worker_execution_ns"]):
        raise ValueError("inconsistent VU1 worker profile")
    return worker["compiled_attempted_pairs"]


def revalidate_p30(archive_path, hashes, prior_archive_hash, evidence, reference, compare):
    """Re-admit completed P30 data, including the repaired final diagnostic, offline."""
    from pathlib import Path
    from tempfile import TemporaryDirectory
    with zipfile.ZipFile(archive_path) as archive, TemporaryDirectory() as tmp:
        if archive.testzip() is not None:
            raise ValueError("P30 archive CRC differs")
        audit = json.loads(archive.read("host-pgo-audit.json"))
        if (audit["schema"] != "ps2-host-ee-pgo-observation-v1" or
                audit["error"] not in (None, "invalid native overlap diagnostic counters") or
                audit["input_sha256"] != hashes or audit["prior_archive_sha256"] != prior_archive_hash or
                audit["combined_pgo"] != evidence or audit["asynchronous_reference"] != reference or
                audit["diagnostic_runs_excluded"] is not True):
            raise ValueError("matching completed P30 observation audit required")
        order = observation_order()
        if [(row["group"], row["variant"], row["folder"], row["diagnostic"])
                for row in audit["runs"]] != order:
            raise ValueError("P30 run inventory differs")
        root = Path(tmp)
        baseline = root / "p22-reference"
        baseline.mkdir()
        for filename, digest in evidence["reference_sha256"].items():
            data = archive.read("p22-reference/" + filename)
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError("P30 archived reference differs: " + filename)
            (baseline / filename).write_bytes(data)
        checks = {}
        for row in audit["runs"]:
            folder = root / row["folder"]
            folder.mkdir()
            variant, diagnostic = row["variant"], row["diagnostic"]
            runner = "candidate_runner_sha256" if variant == "candidate" else "control_runner_sha256"
            dll = "p22_pgo_library" if variant == "candidate" else "p22_control_library"
            for filename in ("report.json", "stdout.log", "stderr.log", "gs-webgpu.ppm"):
                (folder / filename).write_bytes(archive.read(row["folder"] + "/" + filename))
            report = json.loads((folder / "report.json").read_bytes())
            worker = report["vu1_worker"]
            if (row["returncode"] != 4 or row["runner_sha256"] != hashes[runner] or
                    row["ee_library_sha256"] != hashes[dll] or
                    row["report_sha256"] != sha(folder / "report.json") or
                    row["image_sha256"] != sha(folder / "gs-webgpu.ppm") or
                    row["image_sha256"] != evidence["reference_image_sha256"] or
                    row["scheduling"] != scheduling_policies()["observation-join"] or
                    row["worker"] != worker or report["dispatches"] != 40000000 or
                    report["snapshot_kind"] != "stopped" or not row["reference_image_match"] or
                    not row["reference_work_match"] or row["iop_service"]["debt"] or
                    worker["submitted_jobs"] != worker["collected_jobs"] or
                    worker["controller_wait_calls"] != worker["collected_jobs"] or
                    worker["controller_poll_calls"] or worker["controller_empty_polls"] or
                    report["runtime_profile"]["enabled"] != (diagnostic == "ee") or
                    worker["native_overlap_profile"] != (diagnostic == "overlap")):
                raise ValueError("P30 replay evidence differs: " + row["folder"])
            check = compare(baseline, folder, overlap_diagnostic=diagnostic == "overlap")
            if not check["observed_equivalence"]:
                raise ValueError("P30 reference equivalence failed: " + row["folder"])
            checks[row["folder"]] = check
            if diagnostic == "ee":
                if observation_profile_evidence(folder, report) != row["attribution"]:
                    raise ValueError("P30 profile evidence differs")
            elif diagnostic == "overlap":
                overlap = native_overlap_diagnostic(worker)
        groups = []
        for group in (1, 2, 3):
            rows = {row["variant"]: row for row in audit["runs"] if row["group"] == group}
            result = async_group_result([rows["baseline"], rows["control"]], rows["candidate"])
            if not result["performance_comparable"]:
                raise ValueError("P30 performance comparison not comparable")
            groups.append({"group": group, "comparison": result})
    return {"archive_sha256": sha(archive_path), "original_error": audit["error"],
            "observed_equivalence": True, "reference_comparisons": checks,
            "combined_groups": groups, "native_overlap": overlap,
            "offline_revalidation": True}
