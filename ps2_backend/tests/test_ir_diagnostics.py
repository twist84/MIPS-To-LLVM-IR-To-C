"""Differential emitted EE IR annotation and entry-switch graph diagnostics."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from audit_ee_function_overlap import scan_details


def oracle(path):
    pcs, blocks, occurrences, annotations, terminals, switch, graph = scan_details(path, with_graph=True)
    return dict(pcs=sorted(pcs), blocks=sorted(blocks), annotation_occurrences=occurrences,
                annotations=sorted(annotations), has_switch=switch,
                terminals=[dict(pc=pc, members=sorted(terms)) for pc, terms in sorted(terminals.items())],
                graph=[dict(pc=pc, members=sorted(m), internal=sorted(i), external=sorted(e))
                       for pc, (m, i, e) in sorted(graph.items())])


SWITCH = b"""define void @helper() {
bb_0x9990:
  ; 0x9990: ignored helper
}
define void @ee_fn_00001000(ptr %rt) {
entry:
  switch i32 %pc, label %dispatch_unknown [
    i32 4096, label %bb_0x1000
    i32 4104, label %bb_0x1008
    i32 4112, label %bb_0x1010
    i32 0, label %bb_0x0
  ]
bb_0x1000:
  ; 0x1000: repeated
  ; 0x1000: repeated
  call void @ee_count_guest_instruction(ptr %rt, i32 4100, i32 0)
  br i1 %cond, label %bb_0x1008, label %bb_0x2000
bb_0x1008:
  ; 0x1008: terminal
  br label %bb_0x3000
bb_0x2000:
  ; 0x2000: not dispatch entry
bb_0x0:
  ; 0x0: excluded dispatch
}
define void @ee_fn_00002000(ptr %rt) {
bb_0x4000:
  ; 0x4000: ignored second guest
}
"""

FALLBACK = b"""bb_0x1000:
  ; 0x1000: first
  br label %bb_0x1008
bb_0x1008:
  call void @ee_count_guest_instruction(ptr %rt, i32 4104, i32 0)
  br label %bb_0x9999
bb_0x1010:
  br label %bb_0x1008
"""


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="ir-diagnostics-") as temp:
        path = Path(temp).resolve() / "guest module.ll"
        cmd = [str(cli), "ir-diagnostics", str(path)]
        for data in (SWITCH, SWITCH.replace(b"\n", b"\r\n"), FALLBACK, b"",
                     b"define void @helper() {\n; 0x1234: ignored\n}\n",
                     b"; 0xffffffff: last unsigned address",
                     b"bb_0x1000:\n  ; 0x1000: final without newline"):
            path.write_bytes(data)
            result = json.loads(subprocess.run(cmd, capture_output=True, check=True).stdout)
            assert result == dict(schema="ps2-ee-ir-diagnostics-v1", sha256=hashlib.sha256(data).hexdigest(),
                                  size=len(data), scan=oracle(path), runtime_launch_allowed=False)
            assert path.read_bytes() == data
        for data in (b"; 0x100000000: too wide\n",
                     b"call void @ee_count_guest_instruction(ptr %rt, i32 4294967296, i32 0)\n"):
            path.write_bytes(data)
            result = subprocess.run(cmd, capture_output=True)
            assert result.returncode != 0 and not result.stdout, result
            assert path.read_bytes() == data
    print("Emitted EE IR diagnostics differential passed")


if __name__ == "__main__":
    main()
