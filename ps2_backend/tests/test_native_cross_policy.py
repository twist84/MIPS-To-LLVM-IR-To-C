"""Exercise real strict and V5 native parent consumers in both directions."""
import argparse
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

from test_native_generation import ROOT, digest, make_elf, make_vsync_elf, run, run_game, shared_ee_ir
from test_native_vu1 import link_static_table


POLICIES = {
    "strict": ("strict-booth-v1", 20),
    "v5": ("full-significand-native-root-conversion-add-mac-v5", 0x80000018),
}


def deny(args, marker=None):
    result = subprocess.run([str(arg) for arg in args], capture_output=True,
                            encoding="utf-8", errors="replace", timeout=300)
    assert result.returncode == 1, result
    if marker is not None:
        assert marker in result.stderr, result
    return result


def policy_tools(build, name):
    tools = {key: build / binary for key, binary in
             (("recomp", "ee_recomp"), ("runner", "ee_game_runner"),
              ("vu1", "vu1_recomp"), ("fixture", "ee_vu1_aot_fixture"))}
    policy, abi = POLICIES[name]
    for key in ("recomp", "runner", "vu1"):
        assert run([tools[key], "--arithmetic-policy"]).strip() == policy
    for key in ("runner", "vu1"):
        assert int(run([tools[key], "--vu1-aot-abi"])) == abi
    return tools


def generation_pair(cli, compiler, root, current, other, name):
    source, tools = ROOT / "r5900", ROOT / "tools_r5900"
    root.mkdir()
    elf = root / "fixture.elf"
    make_elf(elf)
    image = bytearray(elf.read_bytes())
    for offset, word in ((0x108, 0x03e08021), (0x10c, 0x0c040010),
                         (0x110, 0x24840001), (0x114, 0x0c040018),
                         (0x118, 0x00441021), (0x11c, 0x0200f821),
                         (0x120, 0x24420001), (0x124, 0x03e00008), (0x128, 0),
                         (0x144, 0), (0x148, 0x03e00008), (0x14c, 0),
                         (0x160, 0x24420000), (0x164, 0x03e00008), (0x168, 0),
                         (0x1e0, 0x3f800000)):
        struct.pack_into("<I", image, offset, word)
    elf.write_bytes(image)
    ir = root / "ee" / "ir"
    recomp, runner = current["recomp"], current["runner"]
    run([recomp, elf, ir])
    meta = ir / "ee_functions.json"
    shared_ee_ir.normalize_metadata(meta, elf)
    metadata = json.loads(meta.read_text(encoding="utf-8"))
    assert metadata["arithmetic_policy"] == POLICIES[name][0]
    hashes = {fn["ir_path"]: digest(ir / fn["ir_path"]) for fn in metadata["functions"]}
    shared_ee_ir.publish(meta, run_game.ir_generation_inputs(elf, source, recomp), hashes)
    provenance = ir / ".shared-ir-provenance.json"
    original = (digest(meta), digest(provenance))
    def args(command, translator):
        return [cli, command, elf, meta, translator, source, tools, compiler]

    dest = root / "generation-0"
    receipt = json.loads(run([*args("prepare-generation", recomp), dest, 0, 2]))
    assert receipt["inputs"]["arithmetic_policy"] == POLICIES[name][0]
    manifest = dest / "generation.json"
    assert json.loads(manifest.read_text()) == receipt
    library = dest / receipt["library"]
    original_generation = (digest(manifest), digest(library))
    run([*args("activate-generation", recomp), root, 0, dest.name, digest(manifest)])
    active = root / "native-active.json"
    saved = active.read_bytes()
    assert json.loads(run([*args("check-active", recomp), root, 0]))["pointer"]["generation"] == dest.name

    wrong = root / "foreign-generation"
    deny([*args("prepare-generation", other["recomp"]), wrong, 0, 2],
         "shared EE IR provenance or history differs")
    assert not wrong.exists()
    deny([*args("check-active", other["recomp"]), root, 0])
    deny([*args("activate-generation", other["recomp"]), root, 0, dest.name, digest(manifest)])
    assert active.read_bytes() == saved

    def launch(binary, directory):
        return [*args("run-active", recomp), root, 0, binary, digest(binary),
                directory, 16, 120000]

    matched = root / "matched-session"
    session = json.loads(run(launch(runner, matched)))
    assert not session["timed_out"]
    assert session["runner_environment"]["PS2_EE_ARITHMETIC_POLICY"] == POLICIES[name][0]
    assert (matched / "runner-report.json").is_file()
    refused = root / "foreign-session"
    deny(launch(other["runner"], refused), "arithmetic policy query differs")
    assert not (refused / "runner-report.json").exists()
    assert not (refused / "session.json").exists()
    assert active.read_bytes() == saved
    assert (digest(meta), digest(provenance)) == original
    assert (digest(manifest), digest(library)) == original_generation
    assert all(digest(ir / filename) == value for filename, value in hashes.items())
    run([*args("check-active", recomp), root, 0])
    print(f"{name}: matched generation and session admitted; foreign translator/runner refused", flush=True)


def vu1_pair(compiler, root, builds):
    capture = root / "capture"
    run([builds["strict"]["fixture"], "capture", capture])
    pattern = re.compile(r"(?m)^@vu1_metadata = private constant \[5 x i32\] \[i32 (\d+),")
    modules = {}
    for binary in sorted(capture.glob("*.bin")):
        pc = int(binary.name.split("-")[0], 16)
        modules.clear()
        for name, tools in builds.items():
            ir = root / f"{name}.ll"
            ir.unlink(missing_ok=True)
            result = subprocess.run([str(tools["vu1"]), str(binary), hex(pc), str(ir)],
                                    capture_output=True, text=True, timeout=120)
            if result.returncode == 3:
                break
            result.check_returncode()
            assert pattern.findall(ir.read_text()) == [str(POLICIES[name][1])]
            modules[name] = ir
        if len(modules) == len(builds):
            break
    assert len(modules) == len(builds), "No common supported VU1 capture"
    libraries = {}
    for name, ir in modules.items():
        library = ir.with_suffix(".so")
        run([compiler, "-O3", "-shared", "-fPIC", "-x", "ir", ir, "-o", library])
        libraries[name] = library
    assert digest(libraries["strict"]) != digest(libraries["v5"])
    for name, other in (("strict", "v5"), ("v5", "strict")):
        output = run([builds[name]["fixture"], "policy-admission",
                      libraries[name], libraries[other]])
        assert "Matching compiled VU1 library admitted" in output
        print(f"{name}: matching compiled VU1 admitted, actual {other} library refused", flush=True)


def static_pair(cli, compiler, root, builds):
    # Build two complete native inventories from exactly the same captures.
    # Neither metadata nor table/object bytes are rewritten.
    capture = root / "capture"
    capture_hashes = {p.name: digest(p) for p in capture.glob("*.bin")}
    inventories = {}
    for name, tools in builds.items():
        inventory = root / ("static-" + name)
        receipt = json.loads(run([cli, "build-vu1-static", capture, tools["vu1"],
                                  compiler, inventory]))
        marker = inventory / "vu1-static-receipt.json"
        assert receipt == json.loads(marker.read_text())
        assert (receipt["arithmetic_policy"], receipt["vu1_aot_abi"]) == POLICIES[name]
        assert receipt["recompiler_sha256"] == digest(tools["vu1"])
        assert digest(inventory / "vu1-objects.cmake") == receipt["manifest_sha256"]
        assert len(receipt["programs"]) == 3 and len(receipt["interpreter_only"]) == 1
        assert {row["capture"] for row in receipt["programs"]} | set(
            receipt["interpreter_only"]) == set(capture_hashes)
        objects = [inventory / "table.o"]
        assert digest(objects[0]) == receipt["table_sha256"]
        assert digest(inventory / "ir/table.ll") == receipt["table_ir_sha256"]
        for index, row in enumerate(receipt["programs"]):
            assert row["capture_sha256"] == capture_hashes[row["capture"]]
            obj = inventory / row["object"]
            assert digest(obj) == row["object_sha256"]
            assert digest(inventory / "ir" / f"program_{index}.ll") == row["ir_sha256"]
            objects.append(obj)
        libs = link_static_table(inventory, compiler, objects)
        hashes = {p: digest(p) for p in [marker, inventory / "vu1-objects.cmake",
                                       *objects, libs / "vu1.so"]}
        inventories[name] = (libs, hashes)
    assert digest(inventories["strict"][0] / "vu1.so") != digest(
        inventories["v5"][0] / "vu1.so")
    for name, other in (("strict", "v5"), ("v5", "strict")):
        fixture = builds[name]["fixture"]
        matching, _ = inventories[name]
        foreign, _ = inventories[other]
        # Full replay writes miss captures and replay evidence into its
        # input directory. Each invocation needs a fresh output namespace,
        # while using identical immutable compiled library bytes.
        for label, original, allowed in (("matching", matching, True),
                                         ("foreign", foreign, False),
                                         ("repeat", matching, True)):
            replay_dir = root / f"table-replay-{name}-{label}"
            replay_dir.mkdir()
            library = shutil.copyfile(original / "vu1.so", replay_dir / "vu1.so")
            assert digest(Path(library)) == digest(original / "vu1.so")
            if allowed:
                assert "PASS" in run([fixture, "run", replay_dir])
            else:
                deny([fixture, "run", replay_dir], "VU1 AOT ABI mismatch:")
            assert digest(Path(library)) == digest(original / "vu1.so")
        print(f"{name}: matching complete static table replay passed; "
              f"foreign {other} table refused", flush=True)
    for _, hashes in inventories.values():
        assert all(digest(path) == sha for path, sha in hashes.items())
    assert capture_hashes == {p.name: digest(p) for p in capture.glob("*.bin")}
    return {name: libs.parent / "vu1-objects.cmake"
            for name, (libs, _) in inventories.items()}


def p40_receipt_pair(cli, compiler, root, builds, manifests):
    # Use the real disc supervisor and genuinely static-linked runners.
    # The foreign inventory is valid, but its policy is incompatible
    # with the authenticated EE generation. Do not edit its receipt.
    source, tools = ROOT / "r5900", ROOT / "tools_r5900"
    root.mkdir()
    for name, other in (("strict", "v5"), ("v5", "strict")):
        workspace = root / name
        workspace.mkdir()
        disc = workspace / "disc"
        disc.mkdir()
        elf = disc / "GAME.ELF"
        make_vsync_elf(elf, 1)
        (disc / "SYSTEM.CNF").write_text("BOOT2 = cdrom0:\\\\GAME.ELF;1\n",
                                       encoding="ascii")
        recomp, runner = builds[name]["recomp"], builds[name]["runner"]
        build = runner.parent.parent
        matching_manifest = manifests[name]
        foreign_manifest = manifests[other]

        def configure(manifest):
            run(["cmake", "-S", ROOT, "-B", build,
                 f"-DEE_VU1_AOT_STATIC_MANIFEST={manifest}"])
            run(["cmake", "--build", build, "--parallel", "4",
                 "--target", "ee_game_runner", "--", "-k", "0"])
            assert run([runner, "--arithmetic-policy"]).strip() == POLICIES[name][0]
            assert int(run([runner, "--vu1-aot-abi"])) == POLICIES[name][1]

        def inventory_hashes(manifest):
            folder = manifest.parent
            marker = folder / "vu1-static-receipt.json"
            receipt = json.loads(marker.read_text())
            files = [manifest, marker, folder / "table.o",
                     *[folder / row["object"] for row in receipt["programs"]]]
            return {file: digest(file) for file in files}

        retained = inventory_hashes(matching_manifest) | inventory_hashes(foreign_manifest)
        settings = workspace / "settings.json"

        def command(manifest, dest):
            config = {
                "discard_card_writes": True,
                "runtime": {"session_mode": "Full replay", "unpatched_orc": "0"},
                "p40": {"headless": True, "max_dispatches": 16,
                        "vu1_aot": "static", "require_native_vu1": True,
                        "vu1_static_manifest": str(manifest)},
            }
            settings.write_text(json.dumps(config), encoding="utf-8")
            return [cli, "run-disc-session", workspace, disc, recomp, source, tools,
                    compiler, "auto", 2, runner, digest(runner), dest, settings, 0]

        try:
            configure(matching_manifest)
            admitted = workspace / "matching"
            result = json.loads(run(command(matching_manifest, admitted)))
            session = result["session"]
            assert not session["timed_out"] and session["exit_code"] not in (1, 2)
            assert session["report"] is not None and (admitted / "runner-report.json").is_file()
            assert session["runner_environment"]["PS2_EE_ARITHMETIC_POLICY"] == POLICIES[name][0]
            assert session["runner_environment"]["PS2_VU1_REQUIRE_NATIVE"] == "1"
            assert session["runner_environment"]["PS2_VU1_STATIC_IDENTITY"] != "off"
            cache = Path(result["preparation"]["cache"])
            pointer = cache / "native-active.json"
            saved = pointer.read_bytes()
            rejected = workspace / "foreign"
            deny(command(foreign_manifest, rejected), "static VU1 arithmetic policy differs")
            assert not (rejected / "session.json").exists()
            assert not (rejected / "runner-report.json").exists()
            assert pointer.read_bytes() == saved
            assert all(digest(file) == sha for file, sha in retained.items())
            repeat = workspace / "matching-repeat"
            repeated = json.loads(run(command(matching_manifest, repeat)))
            assert repeated["preparation"]["generation_hit"]
            assert repeated["session"]["report"] is not None
            assert repeated["session"]["exit_code"] == session["exit_code"]
            assert repeated["session"]["runner_environment"]["PS2_VU1_STATIC_IDENTITY"] == (
                session["runner_environment"]["PS2_VU1_STATIC_IDENTITY"])
            for field in ("entry_pc", "final_pc", "dispatches", "exit_reason",
                          "dispatch_status", "guest_instruction_attempts", "gpr_lo", "history"):
                first_report = json.loads((admitted / "runner-report.json").read_text())
                repeat_report = json.loads((repeat / "runner-report.json").read_text())
                assert first_report[field] == repeat_report[field], field
            assert pointer.read_bytes() == saved
            assert all(digest(file) == sha for file, sha in retained.items())
            print(f"{name}: matching P40 static receipt admitted; authentic "
                  f"{other} receipt refused before guest execution", flush=True)
        finally:
            # Later qualification expects an unbound runner in this build.
            configure("")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("cli", "compiler", "strict", "v5"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    cli, compiler = args.cli.absolute(), args.compiler.absolute()
    builds = {name: policy_tools(getattr(args, name).absolute(), name) for name in POLICIES}
    for key in ("recomp", "runner", "vu1", "fixture"):
        assert digest(builds["strict"][key]) != digest(builds["v5"][key])
    with tempfile.TemporaryDirectory(prefix="native-cross-policy-") as temp:
        root = Path(temp).resolve()
        for name, other in (("strict", "v5"), ("v5", "strict")):
            generation_pair(cli, compiler, root / name, builds[name], builds[other], name)
        vu1_pair(compiler, root, builds)
        manifests = static_pair(cli, compiler, root, builds)
        p40_receipt_pair(cli, compiler, root / "p40", builds, manifests)
    print("Real strict/V5 parent cross-policy admission passed", flush=True)


if __name__ == "__main__":
    main()
