# PS1 porting notes

## Extracted baseline

The original R3000A prototype was extracted from the PS2 IOP ahead-of-time
lifter at source ref `47ec43ad343ea579c044d5d9b0854f4567163e7a`. Both frontends
now use the [shared emitter](../../common/src/ir_lifter.cpp). The emitter
generates LLVM IR text and uses the bootstrap IOP execution contract.

## Known semantic differences to close

- The IOP CPU contract does not implement load delay slots. The PlayStation
  R3000A contract must model the delayed destination and value across ordinary
  instructions, branches, fallback, and budget exits.
- The extracted memory helpers assume the IOP's 2 MiB RAM aliases and device
  callback contract. PS1 address decoding, cache-control behavior, scratchpad,
  expansion regions, and MMIO need a separate contract.
- COP0 behavior and exception entry need to be checked against the PS1
  R3000A. The imported lifter intentionally routes COP0 and several exceptional
  instructions to the interpreter.
- The PlayStation GTE is absent from the IOP. COP2/GTE instructions need
  separate decode, state, and lowering.
- The current input is a raw word-aligned binary plus a caller-supplied load
  base. PS-X EXE parsing and conservative code discovery are not implemented.
- No LLVM compiler invocation or native runtime loader is included yet.

## First acceptance checkpoint

Before using generated output for a PS1 program:

1. Define a PS1-specific CPU/AOT ABI with explicit branch-delay and load-delay
   state.
2. Make the lifter retire pending loads in the same order as the interpreter,
   including delay-slot instructions and fallback boundaries.
3. Replace IOP RAM access logic with PS1 physical-address and device callbacks.
4. Compile generated IR with a pinned LLVM toolchain and verify representative
   IR modules.
5. Differentially compare each supported instruction and bounded control-flow
   sequence against a small reference interpreter.
