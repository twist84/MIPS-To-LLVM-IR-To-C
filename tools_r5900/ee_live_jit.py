"""Supervisor side of the opt-in native EE JIT miss protocol.

The native runner alone acknowledges successful live-code admission. IR is
lifted into session-local staging, never into the permanent AOT inventory.
"""
import hashlib
import json
import os
import tempfile
from pathlib import Path
import shutil


def stage_miss(folder, pc, recomp, elf, metadata_path, covered, journal, run, module_path):
    folder.mkdir()
    output = folder / "lift"
    command = [recomp, elf, output, f"--function=0x{pc:08x}"]
    cache = metadata_path.parent / "ee_discovery_cache.bin"
    if cache.is_file():
        command.append(f"--discovery-cache={cache}")
    run(command)
    metadata = json.loads((output / "ee_functions.json").read_text(encoding="utf-8"))
    functions = metadata["functions"]
    if len(functions) != 1:
        raise ValueError("JIT requires exactly one lifted module")
    function = functions[0]
    symbol = f"ee_fn_{pc:08x}"
    if int(function["vaddr"], 0) != pc or function["host_symbol"] != symbol:
        raise ValueError("JIT module entry identity differs")
    if function["unsupported_count"] != 0:
        raise ValueError("JIT pilot refuses unsupported instructions")
    pcs = sorted(int(value, 0) for value in function["owned_instruction_pcs"])
    if len(pcs) != function["insn_count"] or len(pcs) != len(set(pcs)) or not 0 < len(pcs) <= 65536:
        raise ValueError("JIT instruction coverage incomplete")
    blocks = [int(value, 0) for value in function["block_pcs"]]
    if (len(blocks) != len(set(blocks)) or not set(blocks) <= set(pcs) or
            pc not in blocks or pc in covered):
        raise ValueError("JIT block ownership differs")
    blocks = sorted(set(blocks) - set(covered))
    words = [(address, journal.word(address)) for address in pcs]
    source = module_path(function["ir_path"], output)
    raw = source.read_bytes()
    if not 0 < len(raw) <= 16 * 1024 * 1024:
        raise ValueError("JIT IR size invalid")
    # This metadata comes from the trusted existing emitter. Verify the
    # published dispatch cases agree with its complete original block map.
    from audit_ee_entry_shadow import read_module
    parsed = read_module(source)
    if (set(parsed[3]) - {0} != {int(value, 0) for value in function["block_pcs"]} or
            any(address and int(label[3:], 16) != address for address, label in parsed[3].items())):
        raise ValueError("JIT IR and metadata dispatch cases differ")
    ir = folder / "module.ll"
    ir.write_bytes(raw)
    plan = folder / "plan.txt"
    plan.write_text("EE_JIT_V1\n" + f"{pc} {len(words)} {len(blocks)}\n{symbol}\n" +
                    "".join(f"{address} {word}\n" for address, word in words) +
                    "".join(f"{address}\n" for address in blocks),
                    encoding="ascii", newline="\n")
    record = {"entry": pc, "words": words, "ir_sha256": hashlib.sha256(raw).hexdigest(),
              "blocks": blocks, "plan": plan, "plan_sha256": hashlib.sha256(plan.read_bytes()).hexdigest()}
    shutil.rmtree(output)
    return record


def collect_admissions(pending, owned, journal, read_ack):
    admitted = 0
    for sequence, record in list(pending.items()):
        accepted = record["plan"].parent / "accepted.txt"
        if not accepted.is_file():
            continue
        if read_ack(accepted) != [str(record["entry"])]:
            raise ValueError("JIT admission acknowledgement differs")
        if (hashlib.sha256(record["plan"].read_bytes()).hexdigest() != record["plan_sha256"] or
                hashlib.sha256((record["plan"].parent / "module.ll").read_bytes()).hexdigest() != record["ir_sha256"]):
            raise ValueError("JIT plan or module changed after preparation")
        journal.record(record["entry"], record["words"], record["ir_sha256"])
        owned.update(record["blocks"])
        del pending[sequence]
        admitted += 1
        print(f"EE JIT: persisted admitted entry 0x{record['entry']:08x}", flush=True)
    return admitted


def publish_progress(path, aot, admitted):
    """Publish display-only counts; never change the authoritative AOT map."""
    if path is None:
        return
    path = Path(path)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="ascii",
                                         dir=path.parent, delete=False) as stream:
            temporary = Path(stream.name)
            json.dump({"aot": aot, "jit": admitted}, stream)
        os.replace(temporary, path)
        temporary = None
    except OSError as exc:
        # A busy progress reader must not interrupt guest execution.
        print(f"EE JIT progress unavailable: {exc}", flush=True)
    finally:
        if temporary is not None:
            try:
                temporary.unlink(missing_ok=True)
            except OSError:
                pass
