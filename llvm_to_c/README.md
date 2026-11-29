# LLVM IR to C

An architecture-independent, optional backend in the parent project. The
existing LLVM-native pipeline remains the default. R3000A is not a prerequisite;
the first architectural integration target is the existing PS2 IOP lifter.

## Foundation

- Read LLVM textual IR and bitcode through LLVM's parser and verifier.
- Inventory definitions, declarations, globals, opcodes, and call categories.
- Emit deterministic C11 for a strict scalar subset: i1/i8/i16/i32/i64,
  integer add/sub/mul, bitwise operations, shifts, integer comparisons,
  truncation/extension, select, branches, switches, PHIs and returns.
- Use unsigned representations and explicit narrowing to avoid C signed
  overflow and arithmetic-shift implementation dependencies.
- PHI assignments use per-edge staging to preserve parallel copies.
- Refuse unsupported instructions, operands, and ABI constructs. No partial
  translation is published on semantic rejection.

The current contract is defined LLVM execution on compatible C targets.
Poison/undef/freeze semantics, pointer and memory semantics, calls,
intrinsics, globals, floating point, vector and wide types, and narrow
external ABI are not implemented. Do not use this backend for retail
execution yet. LLVM flags can constrain the defined domain; this initial
backend does not diagnose poison produced dynamically on out-of-domain
inputs. Input must not depend on ignored target-specific function attributes.

## Build

Requires a full LLVM development SDK (LLVM 18+; the ordinary compiler-only
distribution is insufficient), C++23 and CMake 4.5.1.

```sh
cmake -S . -B build-llvm-to-c -DMIPS_BUILD_R5900=OFF -DMIPS_BUILD_R3000A=OFF \
  -DMIPS_BUILD_LLVM_TO_C=ON -DLLVM_DIR=/path/to/lib/cmake/llvm
cmake --build build-llvm-to-c --config Release
ctest --test-dir build-llvm-to-c -C Release --output-on-failure
```

Set MIPS_LLVM_TO_C_TESTS=OFF if the reference Clang and Python are unavailable.
The optional converter does not change the existing CPU submodule build
or require either CPU checkout.

```sh
llvm_to_c input.ll output.c
llvm_to_c --inventory input.ll another.bc
```

On rejection the CLI leaves any existing output unchanged. Inventory accepts
multiple verified modules and reports sorted tab-separated aggregate counts.
For large generated inventories, pass bounded batches and aggregate counts.

## Validation and next work

The standalone differential test compiles identical synthetic IR directly
with Clang and through generated C at O0/O2; it checks wraparound, signed
comparisons, arithmetic shifts, narrow conversions, and cyclic PHI copies.
A separate fixture uses the real shared IOP lifter to exercise inventory
and confirm the backend refuses incomplete IOP conversion.

Next: inventory real EE, IOP, and VU1 modules, implement opaque pointers,
alloca/load/store/GEP (including unaligned accesses), direct/indirect calls
and guarded division. Validate the IOP CPU state, callbacks, PC, and budget
against the LLVM-native route before integrating EE. Evaluate JuliaHubOSS
llvm-cbe (LLVM 22) separately as a reference, not an unreviewed dependency.
Windows SDK/ABI and GCC/MSVC generated-C validation remain follow-up work.
No game-specific semantics belong in this backend.
