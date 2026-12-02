#!/usr/bin/env python3
"""Exercise each extra LLVM pipeline with aliases, callbacks and exits."""
import ctypes as C
from pathlib import Path
import sys

import llvmlite.binding as llvm
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_execution_pilot import MODES, run_pipeline

IR = r"""
define internal i64 @read_reg(ptr %p) alwaysinline {
entry:
  %v = load i64, ptr %p
  ret i64 %v
}
define i64 @entry(ptr %cpu, ptr %rt, ptr %observer, i32 %take) {
entry:
  %a = call i64 @read_reg(ptr %cpu)
  %b = call i64 @read_reg(ptr %cpu)
  %sum = add i64 %a, %b
  store i64 %sum, ptr %cpu
  store i64 %a, ptr %cpu
  %c = load i64, ptr %cpu
  %d = load i64, ptr %cpu
  %v = add i64 %c, %d
  %flag = icmp ne i32 %take, 0
  br i1 %flag, label %observe, label %quiet
observe:
  call void %observer(ptr %cpu, ptr %rt)
  br label %join
quiet:
  br label %join
join:
  %after = load i64, ptr %cpu
  %slots = load i64, ptr %rt
  %next = add i64 %slots, 1
  store i64 %next, ptr %rt
  %result = add i64 %after, %v
  br label %exit
exit:
  ret i64 %result
}
"""

def run(mode):
    machine = llvm.Target.from_default_triple().create_target_machine(opt=2)
    with llvm.create_context() as context:
        module = llvm.parse_assembly(IR, context=context)
        module.triple = llvm.get_default_triple()
        module.data_layout = str(machine.target_data)
        module.verify()
        before = str(module)
        if mode:
            run_pipeline(module, machine, mode)
            after = str(module)
            assert before != after, mode
            if mode == "residency":
                assert "call i64 @read_reg" not in after
            if mode == "state-memory":
                assert "store i64 %sum" not in after
            if mode == "block-chain":
                assert len(list(module.get_function("entry").blocks)) < 5
        engine = llvm.create_mcjit_compiler(module, machine)
        try:
            engine.finalize_object()
            ptr = C.POINTER(C.c_uint64)
            callback = C.CFUNCTYPE(None, ptr, ptr)
            entry = C.CFUNCTYPE(C.c_uint64, ptr, ptr, callback, C.c_uint32)(
                engine.get_function_address("entry"))
            results = []
            for alias in (False, True):
                for take in (0, 1):
                    for seed in (0, 1, 7, 2**63, 2**64-1):
                        cpu, rt = C.c_uint64(seed), C.c_uint64(seed ^ 123)
                        cp = C.pointer(cpu)
                        rp = cp if alias else C.pointer(rt)
                        seen = []
                        @callback
                        def observe(c, r):
                            seen.append((c[0], r[0]))
                            c[0] ^= 0x1234
                            r[0] += 5
                        value = entry(cp, rp, observe, take)
                        results.append((value, cpu.value, rt.value, tuple(seen)))
            return results
        finally:
            engine.close()

if __name__ == "__main__":
    llvm.initialize_native_target()
    llvm.initialize_native_asmprinter()
    expected = run(None)
    for mode in MODES:
        assert run(mode) == expected, mode
        print(mode + ": 20 differential cases, IR gate PASS", flush=True)
