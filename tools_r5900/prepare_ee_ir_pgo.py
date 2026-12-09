"""Offline A5 guest IR PGO input inventory. Never launches or changes a cache."""
import argparse
import json
from pathlib import Path
import re

from merge_host_pgo import load, replay, require, sha256


def verified_file(path, expected):
    require(path.is_file() and not path.is_symlink() and path.resolve() == path.absolute(),
            f"Expected an ordinary input file: {path}")
    require(re.fullmatch(r"[0-9a-f]{64}", expected) and sha256(path) == expected,
            f"Input digest differs: {path}")
    return path


def verified_json(path, expected):
    verified_file(path, expected)
    result = load(path)
    verified_file(path, expected)
    return result


def ordinary_orc_inputs(session, receipt):
    journal = receipt["ordinary_discovery_journal"]
    require(journal["schema"] == "ee-jit-discovery-v1" and
            journal["identity"]["elf_sha256"] == receipt["elf_sha256"] and
            journal["identity"]["patch"] == "none", "Discovery journal identity differs")
    entries = {record["entry"]: record for record in journal["entries"]}
    require(len(entries) == len(journal["entries"]), "Duplicate journal entry")
    admissions = receipt["ordinary_discovery_admissions"]
    require(0 < len(admissions) == receipt["expanded_functions"] <= 4096,
            "Incomplete ordinary discovery admission inventory")
    rows = []
    seen = set()
    for sequence, admission in enumerate(admissions, 1):
        record = admission["record"]
        entry = record["entry"]
        require(type(entry) is int and 0 < entry <= 0xffffffff and entry % 4 == 0 and
                admission["sequence"] == sequence and entry not in seen and
                entries.get(entry) == record, "Discovery sequence or journal record differs")
        seen.add(entry)
        symbol = f"ee_fn_{entry:08x}"
        folder = session / "hot-expand" / f"jit-{sequence}"
        module = verified_file(folder / "module.ll", record["ir_sha256"])
        plan = verified_file(folder / "plan.txt", admission["plan_sha256"])
        words = record["words"]
        blocks = admission["blocks"]
        require(0 < len(words) <= 65536 and 0 < len(blocks) <= len(words) and
                entry in blocks and set(blocks).issubset({pair[0] for pair in words}),
                "Invalid admitted ownership")
        expected = (f"EE_JIT_V1\n{entry} {len(words)} {len(blocks)}\n{symbol}\n" +
                    "".join(f"{pc} {word}\n" for pc, word in words) +
                    "".join(f"{pc}\n" for pc in blocks)).encode("ascii")
        require(plan.read_bytes() == expected and
                (folder / "accepted.txt").read_bytes() == f"{entry}\n".encode("ascii"),
                "Discovery plan or acknowledgement differs")
        rows.append({"kind": "orc", "symbol": symbol, "ir": str(module),
                     "ir_sha256": record["ir_sha256"], "sequence": sequence,
                     "plan_sha256": admission["plan_sha256"]})
    return rows


def aot_inputs(receipt):
    selection = receipt["selection"]
    pointer = selection["pointer"]
    library = Path(selection["library"])
    generation = library.parent.parent
    metadata = Path(pointer["metadata"])
    require(pointer["schema"] == "ps2-native-active-v1" and
            generation.name == pointer["generation"] and pointer["profile"] == 5,
            "Expected the retained native profile-5 generation")
    generation_receipt = verified_json(generation / "generation.json", pointer["generation_sha256"])
    require(generation_receipt["schema"] == "ps2-native-source-generation-v1" and
            generation_receipt["complete"] is True and generation_receipt["profile"] == 5 and
            generation_receipt["library"] == "link/" + library.name and
            generation_receipt["library_sha256"] == selection["library_sha256"],
            "Generation identity differs")
    verified_file(library, selection["library_sha256"])
    verified_file(Path(receipt["runner_arguments"][0]), receipt["elf_sha256"])
    inputs = generation_receipt["inputs"]
    meta = verified_json(metadata, inputs["metadata_sha256"])
    provenance = verified_json(metadata.parent / ".shared-ir-provenance.json", inputs["provenance_sha256"])
    hashes = inputs["ir_hashes"]
    require(provenance["ir_hashes"] == hashes and provenance["metadata_sha256"] == inputs["metadata_sha256"],
            "Canonical IR provenance differs")
    batch = verified_json(generation / "batch" / "native-batch.json", generation_receipt["batch_sha256"])
    link = verified_json(generation / "link" / "native-link.json", generation_receipt["link_sha256"])
    require(batch["schema"] == "ps2-native-batch-v1" and batch["complete"] is True and
            batch["identity"] == {"emitter_sha256": generation_receipt["emitter_sha256"],
                                  "target": generation_receipt["target"], "profile": 5} and
            link["schema"] == "ps2-experimental-data-link-v2" and link["complete"] is True and
            link["batch_sha256"] == generation_receipt["batch_sha256"] and
            link["metadata_sha256"] == inputs["metadata_sha256"] and
            link["compiler_sha256"] == generation_receipt["compiler_sha256"] and
            link["target"] == generation_receipt["target"] and
            link["library_sha256"] == selection["library_sha256"], "Batch or link identity differs")
    functions = meta["functions"]
    objects = {row["name"]: row["receipt"] for row in batch["modules"]}
    require(0 < len(functions) == meta["function_count"] == len(hashes) == len(objects) ==
            len(batch["modules"]) == batch["object_count"] == link["function_count"] <= 100000,
            "Incomplete AOT inventory")
    rows = []
    names, symbols = set(), set()
    for fn in functions:
        name = fn["ir_path"]
        symbol = fn["host_symbol"]
        require(re.fullmatch(r"[A-Za-z0-9_-]{1,128}\.ll", name) and
                re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", symbol) and
                name.casefold() not in names and symbol not in symbols, "Duplicate or invalid AOT module")
        names.add(name.casefold())
        symbols.add(symbol)
        row = objects[Path(name).stem]
        require(row["ir_sha256"] == hashes[name] and symbol in row["defined_symbols"] and
                row["optimization_level"] == 5, "AOT emission receipt differs")
        module = verified_file(metadata.parent / name, hashes[name])
        rows.append({"kind": "aot", "symbol": symbol, "ir": str(module),
                     "ir_sha256": hashes[name]})
    return rows, generation_receipt


def capture(session, output):
    session_hash = sha256(session / "session.json")
    receipt, _ = replay(session)
    require(receipt["code_patch"] is None and receipt["data_patch"] is None and
            receipt["publication"] is None, "Expected ordinary unpatched retained replay")
    aot, generation = aot_inputs(receipt)
    orc = ordinary_orc_inputs(session, receipt)
    symbols = {row["symbol"] for row in aot + orc}
    require(len(symbols) == len(aot) + len(orc), "AOT and ORC definition overlap")
    require(sha256(session / "session.json") == session_hash, "Session changed during capture")
    result = {"schema": "ps2-ee-ir-pgo-inputs-v1", "session_sha256": session_hash,
              "elf_sha256": receipt["elf_sha256"], "generation_sha256": receipt["selection"]["pointer"]["generation_sha256"],
              "library_sha256": receipt["selection"]["library_sha256"],
              "runner_sha256": receipt["runner_sha256"], "orc_bridge_sha256": receipt["orc_bridge_sha256"],
              "compiler_sha256": generation["compiler_sha256"], "target": generation["target"],
              "aot_count": len(aot), "orc_count": len(orc), "modules": aot + orc,
              "runtime_launch_allowed": False}
    with output.open("x", encoding="utf-8") as stream:
        json.dump(result, stream, indent=2)
        stream.write("\n")
    print(f"Qualified EE PGO inputs: {len(aot)} AOT, {len(orc)} admitted ORC modules")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--session", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    capture(args.session.resolve(), args.output.absolute())
