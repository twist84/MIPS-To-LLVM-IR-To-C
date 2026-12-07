"""Independent metadata ownership counts and strict patch inventory refusals."""
import copy
import hashlib
import json
from collections import defaultdict
from pathlib import Path
import subprocess
import sys
import tempfile


def pc(value):
    return int(value, 0) if isinstance(value, str) else value


def oracle(meta, queries):
    def index(field):
        rows = defaultdict(set)
        for fn in meta["functions"]:
            for address in fn[field]:
                rows[pc(address)].add(pc(fn["vaddr"]))
        return rows

    def counts(rows):
        return dict(unique_pcs=len(rows), owner_references=sum(map(len, rows.values())),
                    multi_owner_pcs=sum(len(v) > 1 for v in rows.values()))

    words, blocks = index("owned_instruction_pcs"), index("block_pcs")
    return dict(function_count=meta["function_count"], instructions=counts(words), blocks=counts(blocks),
                queries=[dict(pc=p, instruction_owners=sorted(words.get(p, ())),
                              block_owners=sorted(blocks.get(p, ()))) for p in queries])


def main():
    cli = Path(sys.argv[1]).resolve()
    meta = dict(function_count=2, functions=[
        dict(vaddr="0x1000", owned_instruction_pcs=[4096, "0x1004", "0X1008", 4108],
             block_pcs=["0x1000", "0x1008"], insn_count=4),
        dict(vaddr="4104", owned_instruction_pcs=[4104, 4108, "0x1010"],
             block_pcs=[4104, 4112], insn_count=3)])
    with tempfile.TemporaryDirectory(prefix="function-ownership-") as temp:
        path = Path(temp).resolve() / "function metadata.json"
        cmd = [str(cli), "function-ownership", str(path)]
        raw = json.dumps(meta).encode()
        path.write_bytes(raw)
        queries = [4096, 4104, 4108, 4112, 0, 4104, 0xfffffffc]
        expected = oracle(meta, queries)
        expected.update(schema="ps2-function-ownership-v1", metadata_sha256=hashlib.sha256(raw).hexdigest(),
                        runtime_launch_allowed=False)
        actual = json.loads(subprocess.run([*cmd, "0x1000", "4104", "0X100c", "4112", "0",
                                           "0x1008", "0xfffffffc"], capture_output=True, check=True).stdout)
        assert actual == expected
        assert json.loads(subprocess.run(cmd, check=True, capture_output=True).stdout)["queries"] == []
        assert path.read_bytes() == raw

        def refuse(data, args=()):
            path.write_bytes(data)
            result = subprocess.run([*cmd, *args], capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            assert path.read_bytes() == data

        for field, value in (("vaddr", 0), ("vaddr", "0x1008"), ("vaddr", -4),
                             ("vaddr", "0x1001"), ("vaddr", "0x100000000"),
                             ("owned_instruction_pcs", [4096, 4096, 4104, 4108]),
                             ("owned_instruction_pcs", [4096, 4100, 4104, "0x100g"]),
                             ("block_pcs", [4096, 8192]), ("block_pcs", [4096, 4096]),
                             ("block_pcs", [4104]), ("insn_count", 3)):
            bad = copy.deepcopy(meta)
            bad["functions"][0][field] = value
            refuse(json.dumps(bad).encode())
        bad = copy.deepcopy(meta)
        bad["function_count"] = 3
        refuse(json.dumps(bad).encode())
        bad = copy.deepcopy(meta)
        del bad["functions"][0]["owned_instruction_pcs"]
        refuse(json.dumps(bad).encode())
        refuse(b'{"function_count":2,"function_count":0,"functions":[]}')
        for query in ("1", "-4", "0x100000000", "0x", "4junk"):
            refuse(raw, [query])
    print("Function ownership differential passed")


if __name__ == "__main__":
    main()
