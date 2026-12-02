#!/usr/bin/env python3
"""Exact counter and observation differential for the isolated tail pilot."""

import ctypes
from pathlib import Path
import sys

import llvmlite.binding as llvm

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_counter_tail import COUNTER, counter_tail

# This synthetic runtime uses four 64-bit fields at known distinct offsets.
# The sink stands for publication, records the precise pre-instruction
# arguments, and can mutate runtime counters before the next instruction.
SOURCE = (COUNTER.replace(b"ATTEMPT", b"0").replace(b"SLOT", b"8")
          .replace(b"OBSERVER", b"16").replace(b"TRACE", b"24") + b"""
define internal void @ee_publish_instruction_observation(ptr %rt, i32 %pc, i32 %opcode, i32 %kind, i64 %attempt, i64 %slot) noinline cold {
  %p = getelementptr i64, ptr %rt, i64 4
  %n = load i64, ptr %p
  %next = add i64 %n, 1
  store i64 %next, ptr %p
  %a = getelementptr i64, ptr %rt, i64 5
  store i64 %attempt, ptr %a
  %s = getelementptr i64, ptr %rt, i64 6
  store i64 %slot, ptr %s
  %pcp = getelementptr i64, ptr %rt, i64 7
  %pc64 = zext i32 %pc to i64
  store i64 %pc64, ptr %pcp
  %opp = getelementptr i64, ptr %rt, i64 8
  %op64 = zext i32 %opcode to i64
  store i64 %op64, ptr %opp
  %kp = getelementptr i64, ptr %rt, i64 9
  %k64 = zext i32 %kind to i64
  store i64 %k64, ptr %kp
  %mutated = add i64 %attempt, 7
  store i64 %mutated, ptr %rt
  ret void
}
define void @probe(ptr %rt, i32 %pc, i32 %opcode) {
  call void @ee_count_guest_instruction(ptr %rt, i32 %pc, i32 %opcode)
  ret void
}
""")


def compile_probe(source, opt):
    module = llvm.parse_assembly(source.decode("ascii"))
    machine = llvm.Target.from_default_triple().create_target_machine(opt=opt)
    module.triple = llvm.get_default_triple()
    module.data_layout = str(machine.target_data)
    module.verify()
    engine = llvm.create_mcjit_compiler(module, machine)
    engine.finalize_object()
    address = engine.get_function_address("probe")
    assert address
    fn = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32)
    return engine, fn(address)


def run():
    llvm.initialize_native_target()
    llvm.initialize_native_asmprinter()
    candidate, names = counter_tail(SOURCE)
    assert names == ["ee_count_guest_instruction"]
    assert b"musttail call void @ee_publish_count_tail" in candidate
    assert counter_tail(candidate) == (candidate, [])
    for bad in (
        SOURCE.replace(b"%new_count = add i64 %old_count, 1",
                       b"%new_count = add i64 %old_count, 2"),
        SOURCE.replace(b"i32 %opcode) {\nentry:",
                       b"i32 %opcode, ptr %cpu, i64 %weight) {\nentry:", 1),
        SOURCE.replace(b"i64 24\n", b"i64 16\n"),
        SOURCE.replace(b"noinline cold", b"noinline"),
    ):
        assert counter_tail(bad) == (bad, [])
    cases = 0
    mask = (1 << 64) - 1
    for opt in (0, 3):
        base_engine, baseline = compile_probe(SOURCE, opt)
        trial_engine, trial = compile_probe(candidate, opt)
        baseline(None, 1, 2)
        trial(None, 1, 2)
        for observer in (0, 1):
            for trace in (0, 1):
                for count, slot in ((0, 5), (mask, mask), (mask - 1, 11)):
                    state = [count, slot, observer, trace] + [0] * 6
                    a = (ctypes.c_uint64 * 10)(*state)
                    b = (ctypes.c_uint64 * 10)(*state)
                    for step in range(4):
                        pc, op = 0x1000 + step * 4, 0xFFFFFFFF - step
                        baseline(a, pc, op)
                        trial(b, pc, op)
                        count = (count + 1) & mask
                        slot = (slot + 1) & mask
                        assert list(a) == list(b)
                        assert list(b[4:]) == (
                            [step + 1, count, slot, pc, op, 0]
                            if observer or trace else [0] * 6)
                        if observer or trace:
                            count = (count + 7) & mask
                        assert b[0] == count and b[1] == slot
                        cases += 1
        base_engine.close()
        trial_engine.close()
    print(f"EE counter tail: {cases} matched instruction events, null and rejection cases")


if __name__ == "__main__":
    run()
