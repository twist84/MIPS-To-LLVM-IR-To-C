# R3000A LLVM IR

An experimental static recompilation project for PlayStation software built
around the PlayStation's R3000A-derived CPU and LLVM IR.

The frontend uses the [shared bootstrap lifter](../common/) also used by the
PS2 IOP translator. It currently follows the IOP execution contract, including
immediate load writeback. The [porting notes](docs/PS1_PORTING_NOTES.md) describe
the load delay and memory work required for PlayStation execution.

Build the prototype from the monorepo root:

```sh
cmake -S r3000a -B build-r3000a
cmake --build build-r3000a
build-r3000a/r3000a-lift input.bin 0x80010000 output.ll guest_entry
```

The imported frontend is based on
[R3000A-LLVM-IR at 6d729ec](https://github.com/twist84/R3000A-LLVM-IR/commit/6d729ec).

## Scope

The project will separate CPU recompilation from the PS2 runtime and grow
toward static recompilation of PlayStation executables:

1. Extract the reusable MIPS-I decoder/lowering from the IOP recompiler.
2. Define a PlayStation CPU state and execution ABI, including load-delay,
   branch-delay, exception, and memory behavior.
3. Parse PS-X EXE files and conservatively discover reachable code.
4. Emit and compile LLVM IR for supported instructions, with precise fallback
   at unsupported instructions and hardware boundaries.
5. Add PlayStation-specific COP0 and GTE support after the integer CPU path
   has differential coverage.

The first milestone is CPU translation of a small synthetic MIPS-I program.
It does not include a BIOS, game assets, a complete PlayStation emulator, or a
claim of compatibility with commercial games.

## Design constraints

- Guest behavior and exception semantics belong in the generated IR and the
  CPU contract, not in game-specific runtime patches.
- Unsupported or ambiguous instructions must exit with enough state for a
  correct interpreter fallback.
- Static discovery must not classify every aligned word as code.
- The build must not require proprietary BIOS or game files.
- PS2 IOP behavior is reference material only; PlayStation-specific behavior
  must be independently specified and validated.
