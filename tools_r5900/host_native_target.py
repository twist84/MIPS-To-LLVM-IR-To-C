"""P41: isolate host C++ CPU targeting on the accepted P40 VU1 inventory."""
import json
import re
import subprocess
from pathlib import Path

from replay_ee_dedup_experiment import sha
from vu1_register_pilot import host_configuration, save_runner
from vu1_clz_experiment import inventory_hashes, logged, require, zen2_target_evidence


def native_host_config(config):
    """Keep all existing CMake options, append only C++ architecture selection."""
    prefix = "-DCMAKE_CXX_FLAGS="
    matches = [arg for arg in config if arg.startswith(prefix)]
    require(len(matches) <= 1, "duplicate CXX flags")
    for arg in config:
        if arg.startswith("-DCMAKE_CXX_FLAGS"):
            require(not re.search(r"(?:^|\s|=)(?:-march=|-mcpu=|-mtune=|/arch:|-mavx|-mno-avx)", arg, re.I),
                    "existing C++ CPU override")
    old = matches[0][len(prefix):] if matches else ""
    return [arg for arg in config if not arg.startswith(prefix)] + [prefix + (old + " ").lstrip() + "-march=native"]


def prepare_host_target(a, root, env, p40, p36, dependencies, archived, summary):
    source = root / "r5900"
    pin = subprocess.check_output(["git", "-C", str(source), "rev-parse", "HEAD"], text=True).strip()
    require(pin == p40["native_target_build"]["r5900_sha"], "P41 source pin differs")
    subprocess.run(["git", "-C", str(source), "diff", "--quiet", "HEAD", "--"], check=True)
    inventory = a.host_target_prior.resolve().with_suffix("") / "native-target-inventory"
    expected = p40["native_target_build"]["candidate_inventory_sha256"]
    require(inventory_hashes(inventory) == expected, "retained P40 native inventory differs")
    profile = a.host_target_prior.resolve().with_suffix("") / "p36-training.profdata"
    require(sha(profile) == p40["native_target_build"]["profile_sha256"] ==
            p36["matched_host_pgo"]["profile_sha256"]["merged"], "P41 PGO profile differs")
    # Read the retained P22 receipt, not an assumed generic EE target.
    ee_receipt_path = a.ee_library.parent.parent / "receipt.json"
    if ee_receipt_path.is_file():
        ee = json.loads(ee_receipt_path.read_bytes())
        require(ee["builds"]["use"]["library_sha256"] == sha(a.ee_library), "P22 local receipt differs")
        summary["ee_target_receipt"] = {"receipt_sha256": sha(ee_receipt_path),
                                        "original_native_target": ee["original_native_target"],
                                        "compiler_flags": ee["compiler_flags"],
                                        "use_flags": ee["builds"]["use"]["flags"]}
    else:
        summary["ee_target_receipt"] = None
    isolated = a.out / "host-cpu-target-build"
    config, _ = host_configuration(root, a.build_dir, isolated)
    compilers = [arg.split("=", 1)[1] for arg in config if arg.startswith("-DCMAKE_CXX_COMPILER=")]
    require(len(compilers) == 1, "explicit Clang C++ compiler required")
    cxx = Path(compilers[0])
    version = subprocess.check_output([str(cxx), "--version"], env=env, stderr=subprocess.STDOUT)
    require(version.decode("utf-8", errors="replace") == p36["matched_host_pgo"]["tool_versions"]["clang"],
            "P41 compiler differs")
    config += ["-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF",
               "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=OFF",
               "-DEE_HOST_RUNTIME_IPO=ON", "-DEE_HOST_RUNTIME_PGO=USE",
               "-DEE_HOST_RUNTIME_PGO_DATA=" + str(profile),
               "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(inventory / "vu1-objects.cmake"),
               "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"]
    native = native_host_config(config)
    probe = a.out / "host-target-probe.cpp"
    probe.write_text("int probe() { return 0; }\n", encoding="ascii")
    archived.append(probe)
    target_log = a.out / "host-native-target.log"
    logged([cxx, "-march=native", "-###", "-c", probe], target_log, env, archived)
    target = zen2_target_evidence(target_log.read_text(encoding="utf-8", errors="replace"))
    require(set(target["features"]) == set(p40["native_target_inventory"]["target_evidence"]["features"]),
            "host and guest native feature detection differs")

    def build(label, args, targeted):
        logged(args, a.out / (label + "-configure.log"), env, archived)
        log = a.out / (label + "-build.log")
        logged(["cmake", "--build", isolated, "--config", "Release", "--target", "ee_game_runner",
                "--parallel", a.jobs, "--verbose"], log, env, archived)
        commands = json.loads((isolated / "compile_commands.json").read_bytes())
        runtime = [row for row in commands if re.search(r"CMakeFiles[/\\](?:ee_core|iop_cpu|ee_game_runner)\.dir", row["command"])]
        cpp = [row for row in runtime if Path(row["file"]).suffix.lower() in (".cpp", ".cc", ".cxx")]
        require(cpp and any(Path(row["file"]).name == "ee_game_runner_main.cpp" for row in cpp),
                "missing runtime compile command inventory")
        require(all(("-march=native" in row["command"]) == targeted for row in cpp),
                "runtime target flag differs")
        require(any("-flto=thin" in row["command"] and "-fprofile-instr-use=" in row["command"] for row in cpp)
                and not any("-fprofile-instr-generate" in row["command"] for row in cpp),
                "runtime PGO/ThinLTO evidence differs")
        evidence = a.out / (label + "-commands.json")
        evidence.write_text(json.dumps(commands, indent=2) + "\n", encoding="utf-8")
        archived.append(evidence)
        runner = save_runner(isolated, a.out / ("runner-" + label))
        require({x.name: sha(x) for x in runner.parent.glob("*.dll")} == dependencies,
                "host target changed shared dependencies")
        return runner, len(cpp)

    control, count = build("host-target-control", config, False)
    c_objects = {x.relative_to(isolated).as_posix(): sha(x)
                 for x in isolated.rglob("*.c.obj") if x.is_file()}
    candidate, count2 = build("host-target-candidate", native, True)
    require(count == count2 and sha(control) != sha(candidate), "host target build inventory differs")
    require(c_objects == {x.relative_to(isolated).as_posix(): sha(x)
                         for x in isolated.rglob("*.c.obj") if x.is_file()},
            "C object changed in C++ target-only experiment")
    require(inventory_hashes(inventory) == expected, "P40 guest inventory changed")
    summary["host_target_build"] = {"control_sha256": sha(control), "candidate_sha256": sha(candidate),
                                    "candidate_inventory_sha256": expected, "profile_sha256": sha(profile),
                                    "r5900_sha": pin, "target_evidence": target,
                                    "runtime_cpp_commands": count, "unchanged_c_objects": len(c_objects),
                                    "control_config": config, "candidate_config": native}
    return control, candidate, inventory, profile
