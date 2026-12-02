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
